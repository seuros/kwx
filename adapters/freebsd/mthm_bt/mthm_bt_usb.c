/*
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2026 Abdelkader Boudih <seuros@FreeBSD.org>
 */

#include <sys/param.h>
#include <sys/systm.h>
#include <sys/bus.h>
#include <sys/condvar.h>
#include <sys/eventhandler.h>
#include <sys/firmware.h>
#include <sys/kernel.h>
#include <sys/lock.h>
#include <sys/malloc.h>
#include <sys/module.h>
#include <sys/mutex.h>
#include <sys/sx.h>
#include <sys/sysctl.h>
#include <sys/time.h>

#include <dev/usb/usb.h>
#include <dev/usb/usbdi.h>
#include <dev/usb/usb_core.h>
#include <dev/usb/usb_process.h>
#include <dev/usb/usb_device.h>
#include <dev/usb/usb_hub.h>

#include <netgraph/bluetooth/include/ng_bluetooth.h>

#include "usbdevs.h"

#include "vendors/mediatek/bluetooth/bt.h"
#include "vendors/mediatek/coexistence/mthm_coex.h"

#define	MTHM_BT_FW_PARENT	"mtfm7925fw"
#define	MTHM_BT_FW_IMAGE	"mtfm7925bt"
#define	MTHM_BT_USB_TIMEOUT_MS	5000
#define	MTHM_BT_USB_STOP_MS	250
#define	MTHM_BT_DUMP_MAX	32
#define	MTHM_BT_FAILURES_MAX	3

#define	MTHM_BT_DBG_WIRE	1
#define	MTHM_BT_DBG_ALL		2

enum mthm_bt_func {
	MTHM_BT_FUNC_OFF,
	MTHM_BT_FUNC_ON,
	MTHM_BT_FUNC_UNKNOWN,
};

struct mthm_bt_softc {
	struct usb_device	*udev;
	struct kwx_chip		*chip;
	const struct firmware	*fw;
	const struct firmware	*fw_parent;
	eventhandler_tag	 shutdown_tag;
	enum mthm_bt_func	 func;
	bool			 down;
	bool			 resuming;
};

struct mthm_bt_usb {
	device_t		 dev;
	struct usb_device	*udev;
	usb_timeout_t		 timeout;
	const bool		*stop;
	bool			 mute;
	bool			 quiet;
};

static SYSCTL_NODE(_hw, OID_AUTO, mthm_bt, CTLFLAG_RD | CTLFLAG_MPSAFE, 0,
    "MediaTek MT7925 Bluetooth");

static int mthm_bt_debug;
SYSCTL_INT(_hw_mthm_bt, OID_AUTO, debug, CTLFLAG_RWTUN, &mthm_bt_debug, 0,
    "1 logs control transfers, 2 every fragment and poll");

static int mthm_bt_disable;
SYSCTL_INT(_hw_mthm_bt, OID_AUTO, disable, CTLFLAG_RWTUN, &mthm_bt_disable, 0,
    "Leave the Bluetooth function alone");

static int mthm_bt_failures;
SYSCTL_INT(_hw_mthm_bt, OID_AUTO, failures, CTLFLAG_RW, &mthm_bt_failures, 0,
    "Consecutive failed setups; the device is declined after 3");

static char mthm_bt_last[160] = "not attached";
SYSCTL_STRING(_hw_mthm_bt, OID_AUTO, last, CTLFLAG_RD, mthm_bt_last,
    sizeof(mthm_bt_last), "Result of the last setup, resume or power off");

#define	MTHM_BT_DEV(v, p)						\
	{ USB_VP(v, p), USB_IFACE_CLASS(UICLASS_WIRELESS),		\
	  USB_IFACE_SUBCLASS(UISUBCLASS_RF),				\
	  USB_IFACE_PROTOCOL(UIPROTO_BLUETOOTH) }

static const STRUCT_USB_HOST_ID mthm_bt_devs[] = {
	MTHM_BT_DEV(USB_VENDOR_MEDIATEK, 0x7925),
	MTHM_BT_DEV(USB_VENDOR_MEDIATEK, 0x8c37),
};

static kobj_class_t mthm_bt_baseclasses[] = { NULL, NULL };
static driver_t mthm_bt_driver;
static size_t mthm_bt_sc_off;
static bool mthm_bt_registered;
static bool mthm_bt_nofw_logged;
static bool mthm_bt_nofw_preroot;
static eventhandler_tag mthm_bt_mountroot_tag;

#define	MTHM_BT_SC(dev)							\
	((struct mthm_bt_softc *)((char *)device_get_softc(dev) +	\
	    mthm_bt_sc_off))

static void
mthm_bt_usb_dump(struct mthm_bt_usb *u, bool submit,
    const struct usb_device_request *req, const uint8_t *data, uint16_t len)
{
	char hex[MTHM_BT_DUMP_MAX * 2 + MTHM_BT_DUMP_MAX / 4 + 1];
	bool in;
	int i, o;

	if (mthm_bt_debug < MTHM_BT_DBG_WIRE ||
	    (u->mute && mthm_bt_debug < MTHM_BT_DBG_ALL))
		return;
	in = (req->bmRequestType & UT_READ) != 0;
	for (i = 0, o = 0; data != NULL && i < len && i < MTHM_BT_DUMP_MAX;
	    i++)
		o += snprintf(hex + o, sizeof(hex) - o, "%s%02x",
		    i != 0 && i % 4 == 0 ? " " : "", data[i]);
	hex[o] = '\0';

	if (submit)
		device_printf(u->dev,
		    "S C%c s %02x %02x %04x %04x %04x %u %s%s\n",
		    in ? 'i' : 'o', req->bmRequestType, req->bRequest,
		    UGETW(req->wValue), UGETW(req->wIndex),
		    UGETW(req->wLength), UGETW(req->wLength),
		    in ? "<" : "= ", in ? "" : hex);
	else
		device_printf(u->dev, "C C%c 0 %u%s%s\n", in ? 'i' : 'o', len,
		    in ? (len != 0 ? " = " : "") : " >", in ? hex : "");
}

static int
mthm_bt_usb_errno(usb_error_t uerr)
{
	switch (uerr) {
	case USB_ERR_TIMEOUT:
		return (ETIMEDOUT);
	case USB_ERR_CANCELLED:
	case USB_ERR_NOT_CONFIGURED:
	case USB_ERR_NO_ADDR:
		return (ENXIO);
	default:
		return (EIO);
	}
}

static int
mthm_bt_usb_ctrl(struct mthm_bt_usb *u, uint8_t type, uint8_t request,
    uint16_t value, uint16_t index, void *buf, uint16_t len,
    uint16_t *actlen)
{
	struct usb_device_request req;
	usb_error_t uerr;
	uint16_t act;
	bool in;

	if (u->stop != NULL && atomic_load_bool(u->stop))
		return (ENXIO);
	in = (type & UT_READ) != 0;
	req.bmRequestType = type;
	req.bRequest = request;
	USETW(req.wValue, value);
	USETW(req.wIndex, index);
	USETW(req.wLength, len);

	mthm_bt_usb_dump(u, true, &req, buf, len);
	act = 0;
	uerr = usbd_do_request_flags(u->udev, NULL, &req, buf,
	    in ? USB_SHORT_XFER_OK : 0, &act, u->timeout);
	if (uerr != USB_ERR_NORMAL_COMPLETION) {
		if (!u->quiet || mthm_bt_debug >= MTHM_BT_DBG_WIRE)
			device_printf(u->dev,
			    "C C%c %02x %02x %04x %04x: %s\n", in ? 'i' : 'o',
			    type, request, value, index, usbd_errstr(uerr));
		return (mthm_bt_usb_errno(uerr));
	}
	mthm_bt_usb_dump(u, false, &req, buf, in ? act : len);
	if (actlen != NULL)
		*actlen = act;
	return (0);
}

static int
mthm_bt_usb_ctrl_in(void *arg, uint8_t type, uint8_t request, uint16_t value,
    uint16_t index, void *buf, uint16_t len, uint16_t *actlen)
{
	return (mthm_bt_usb_ctrl(arg, type, request, value, index, buf, len,
	    actlen));
}

static int
mthm_bt_usb_ctrl_out(void *arg, uint8_t type, uint8_t request,
    uint16_t value, uint16_t index, const void *buf, uint16_t len)
{
	return (mthm_bt_usb_ctrl(arg, type, request, value, index,
	    __DECONST(void *, buf), len, NULL));
}

static int
mthm_bt_usb_hci_cmd(void *arg, const void *cmd, uint16_t len)
{
	struct mthm_bt_usb *u = arg;
	const uint8_t *p = cmd;

	u->mute = len > MTHM_BT_HCI_CMD_HDR + MTHM_BT_WMT_HDR &&
	    p[4] == MTHM_BT_WMT_PATCH_DWNLD &&
	    p[7] == MTHM_BT_WMT_PKT_CONTINUE;
	return (mthm_bt_usb_ctrl(u, UT_WRITE_CLASS_DEVICE, 0, 0, 0,
	    __DECONST(void *, cmd), len, NULL));
}

static int
mthm_bt_usb_poll_event(void *arg, void *buf, uint16_t len, uint16_t *actlen)
{
	return (mthm_bt_usb_ctrl(arg, MTHM_BT_REQT_WMT_EVT,
	    MTHM_BT_REQ_WMT_EVT, MTHM_BT_WMT_EVT_VALUE, 0, buf, len, actlen));
}

static void
mthm_bt_usb_sleep_us(void *arg __unused, uint32_t us)
{
	pause_sbt("mthmbt", ustosbt(us), 0, 0);
}

static uint64_t
mthm_bt_usb_uptime_us(void *arg __unused)
{
	return (sbttous(sbinuptime()));
}

static void
mthm_bt_usb_open(struct mthm_bt_usb *u, struct mthm_bt_transport *t,
    device_t dev, struct usb_device *udev, usb_timeout_t timeout, bool quiet)
{
	u->dev = dev;
	u->udev = udev;
	u->timeout = timeout;
	u->stop = NULL;
	u->mute = false;
	u->quiet = quiet;
	t->arg = u;
	t->ctrl_in = mthm_bt_usb_ctrl_in;
	t->ctrl_out = mthm_bt_usb_ctrl_out;
	t->hci_cmd = mthm_bt_usb_hci_cmd;
	t->poll_event = mthm_bt_usb_poll_event;
	t->sleep_us = mthm_bt_usb_sleep_us;
	t->uptime_us = mthm_bt_usb_uptime_us;
}

static const struct firmware *
mthm_bt_usb_fw_get(const struct firmware **parent)
{
	const struct firmware *fw;

	*parent = firmware_get_flags(MTHM_BT_FW_PARENT, FIRMWARE_GET_NOWARN);
	fw = firmware_get_flags(MTHM_BT_FW_IMAGE, FIRMWARE_GET_NOWARN);
	if (fw == NULL && *parent != NULL) {
		firmware_put(*parent, 0);
		*parent = NULL;
	}
	return (fw);
}

static void
mthm_bt_usb_fw_put(const struct firmware *fw, const struct firmware *parent)
{
	firmware_put(fw, 0);
	if (parent != NULL)
		firmware_put(parent, 0);
}

static int
mthm_bt_usb_super(device_t dev, kobjop_desc_t desc)
{
	kobj_method_t *m;

	m = kobj_lookup_method(mthm_bt_baseclasses[0], NULL, desc);
	return (((device_attach_t *)m->func)(dev));
}

static int
mthm_bt_usb_probe(device_t dev)
{
	struct usb_attach_arg *uaa = device_get_ivars(dev);

	if (uaa->usb_mode != USB_MODE_HOST || uaa->info.bIfaceIndex != 0)
		return (ENXIO);
	if (usbd_lookup_id_by_info(mthm_bt_devs, sizeof(mthm_bt_devs),
	    &uaa->info) == NULL)
		return (ENXIO);
	if (mthm_bt_disable != 0) {
		strlcpy(mthm_bt_last, "disabled by hw.mthm_bt.disable",
		    sizeof(mthm_bt_last));
		return (ENXIO);
	}
	if (mthm_bt_failures >= MTHM_BT_FAILURES_MAX) {
		snprintf(mthm_bt_last, sizeof(mthm_bt_last),
		    "disabled after %d failures", mthm_bt_failures);
		return (ENXIO);
	}
	return (BUS_PROBE_DEFAULT);
}

static int
mthm_bt_usb_off(device_t dev, const char *why)
{
	struct mthm_bt_softc *sc = MTHM_BT_SC(dev);
	struct mthm_bt_session s;
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct mthm_bt_usb u;
	int error;

	if (sc->func == MTHM_BT_FUNC_OFF)
		return (0);
	if (sc->udev == NULL || !usbd_device_attached(sc->udev)) {
		error = ENXIO;
		strlcpy(res.errmsg, "device gone", sizeof(res.errmsg));
	} else {
		mthm_bt_usb_open(&u, &t, dev, sc->udev, MTHM_BT_USB_STOP_MS,
		    true);
		mthm_bt_begin(&s, &t, &res, MTHM_BT_STOP_BUDGET_US);
		error = mthm_bt_stop(&s);
	}
	if (error == 0) {
		sc->func = MTHM_BT_FUNC_OFF;
		snprintf(mthm_bt_last, sizeof(mthm_bt_last), "off at %s", why);
		return (0);
	}
	sc->func = MTHM_BT_FUNC_UNKNOWN;
	snprintf(mthm_bt_last, sizeof(mthm_bt_last),
	    "unknown: power off at %s failed, error %d: %s", why, error,
	    res.errmsg);
	device_printf(dev, "bluetooth function state %s\n", mthm_bt_last);
	return (error);
}

static int
mthm_bt_usb_shutdown(device_t dev)
{
	struct mthm_bt_softc *sc = MTHM_BT_SC(dev);

	if (KERNEL_PANICKED())
		return (0);
	bus_topo_lock();
	sc->down = true;
	while (sc->resuming)
		mtx_sleep(&sc->resuming, bus_topo_mtx(), 0, "mthmbt", 0);
	bus_topo_unlock();
	mthm_coex_bt_state(sc->chip, false);
	(void)mthm_bt_usb_off(dev, "shutdown");
	return (0);
}

static void
mthm_bt_usb_shutdown_event(void *arg, int howto __unused)
{
	(void)mthm_bt_usb_shutdown(arg);
}

static int
mthm_bt_usb_attach(device_t dev)
{
	struct usb_attach_arg *uaa = device_get_ivars(dev);
	struct mthm_bt_softc *sc = MTHM_BT_SC(dev);
	const struct firmware *fw, *parent;
	struct mthm_bt_session s;
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct mthm_bt_image img;
	struct mthm_bt_usb u;
	uint64_t start;
	uintmax_t ms;
	int error, unit;

	fw = mthm_bt_usb_fw_get(&parent);
	if (fw == NULL) {
		snprintf(mthm_bt_last, sizeof(mthm_bt_last),
		    "firmware image %s not available", MTHM_BT_FW_IMAGE);
		if (!mthm_bt_nofw_logged)
			device_printf(dev, "%s%s\n", mthm_bt_last,
			    root_mounted() ? "" : ", will retry once root "
			    "is mounted");
		mthm_bt_nofw_logged = true;
		if (!root_mounted())
			mthm_bt_nofw_preroot = true;
		return (ENXIO);
	}
	mthm_bt_nofw_logged = false;

	mthm_bt_usb_open(&u, &t, dev, uaa->device, MTHM_BT_USB_TIMEOUT_MS,
	    false);
	start = mthm_bt_usb_uptime_us(NULL);
	mthm_bt_begin(&s, &t, &res, MTHM_BT_START_BUDGET_US);
	error = mthm_bt_image_parse(&img, fw->data, fw->datasize, &res);
	if (error == 0)
		error = mthm_bt_start(&s, &img, true);
	if (error != 0)
		mthm_bt_usb_fw_put(fw, parent);
	ms = (mthm_bt_usb_uptime_us(NULL) - start) / 1000;

	if (res.chip_id != 0)
		device_printf(dev, "MT7925 Bluetooth, chip %#x hw %#x "
		    "fw %#x flavor %#x\n", res.chip_id, res.hw_id, res.fw_ver,
		    res.fw_flavor);
	if (res.errmsg_first[0] != '\0')
		device_printf(dev, "setup failed: %s\n", res.errmsg_first);
	if (error != 0) {
		snprintf(mthm_bt_last, sizeof(mthm_bt_last),
		    "%sfailed after %ju ms, error %d: %s",
		    res.recover ? "recovery required: " : "", ms, error,
		    res.errmsg);
		device_printf(dev, "bluetooth setup failed: %s\n",
		    res.errmsg);
		if (error != ENXIO &&
		    ++mthm_bt_failures == MTHM_BT_FAILURES_MAX)
			device_printf(dev, "giving up after %d failures; "
			    "set hw.mthm_bt.failures=0 to try again\n",
			    mthm_bt_failures);
		if (res.reenumerate &&
		    uaa->device->re_enumerate_wait == USB_RE_ENUM_DONE) {
			device_printf(dev, "re-enumerating after the "
			    "subsystem reset\n");
			usbd_start_re_enumerate(uaa->device);
		} else if (res.reenumerate) {
			snprintf(mthm_bt_last, sizeof(mthm_bt_last),
			    "recovery required: subsystem reset during a "
			    "re-enumeration, re-enumerate the device");
			device_printf(dev, "%s\n", mthm_bt_last);
		}
		return (ENXIO);
	}

	mthm_bt_failures = 0;
	snprintf(mthm_bt_last, sizeof(mthm_bt_last),
	    "ready in %ju ms: %u sections, %u present, %u downloaded, "
	    "%u fragments, %u polls, %u stale events", ms, res.sections,
	    res.present, res.downloaded, res.fragments, res.polls,
	    res.drained);
	device_printf(dev, "%u sections: %u present, %u downloaded, "
	    "%u fragments\n", res.sections, res.present, res.downloaded,
	    res.fragments);
	device_printf(dev, "bluetooth firmware ready in %ju ms\n", ms);

	sc->udev = uaa->device;
	sc->func = MTHM_BT_FUNC_ON;
	error = mthm_bt_usb_super(dev, &device_attach_desc);
	if (error != 0) {
		(void)mthm_bt_usb_off(dev, "failed attach");
		mthm_bt_usb_fw_put(fw, parent);
		return (error);
	}
	sc->fw = fw;
	sc->fw_parent = parent;
	unit = 0;
	(void)resource_int_value(device_get_name(dev), device_get_unit(dev),
	    "chip", &unit);
	sc->chip = mthm_coex_bt_attach(dev, unit);
	mthm_coex_bt_state(sc->chip, true);
	sc->shutdown_tag = EVENTHANDLER_REGISTER(shutdown_post_sync,
	    mthm_bt_usb_shutdown_event, dev, SHUTDOWN_PRI_DEFAULT);
	return (0);
}

static int
mthm_bt_usb_detach(device_t dev)
{
	struct mthm_bt_softc *sc = MTHM_BT_SC(dev);
	struct kwx_chip *chip;
	int error;

	bus_topo_assert();
	sc->down = true;
	while (sc->resuming)
		mtx_sleep(&sc->resuming, bus_topo_mtx(), 0, "mthmbt", 0);
	if (sc->shutdown_tag != NULL)
		EVENTHANDLER_DEREGISTER(shutdown_post_sync, sc->shutdown_tag);
	sc->shutdown_tag = NULL;
	error = mthm_bt_usb_super(dev, &device_detach_desc);
	if (error != 0) {
		sc->down = false;
		sc->shutdown_tag = EVENTHANDLER_REGISTER(shutdown_post_sync,
		    mthm_bt_usb_shutdown_event, dev, SHUTDOWN_PRI_DEFAULT);
		return (error);
	}
	chip = sc->chip;
	sc->chip = NULL;
	(void)mthm_bt_usb_off(dev, "detach");
	mthm_coex_bt_detach(chip, dev);
	mthm_bt_usb_fw_put(sc->fw, sc->fw_parent);
	sc->fw = sc->fw_parent = NULL;
	return (0);
}

static int
mthm_bt_usb_suspend(device_t dev)
{
	mthm_coex_bt_state(MTHM_BT_SC(dev)->chip, false);
	return (mthm_bt_usb_super(dev, &device_suspend_desc));
}

static int
mthm_bt_usb_resume(device_t dev)
{
	struct mthm_bt_softc *sc;
	const struct firmware *fw;
	struct mthm_bt_session s;
	struct mthm_bt_transport t;
	struct mthm_bt_result res;
	struct mthm_bt_image img;
	struct mthm_bt_usb u;
	int error, serror;

	bus_topo_lock();
	if (!device_is_attached(dev) || MTHM_BT_SC(dev)->down) {
		bus_topo_unlock();
		return (0);
	}
	if (MTHM_BT_SC(dev)->resuming) {
		bus_topo_unlock();
		return (EBUSY);
	}
	sc = MTHM_BT_SC(dev);
	sc->resuming = true;
	bus_topo_unlock();
	fw = sc->fw;
	if (fw == NULL || sc->udev == NULL) {
		error = ENOENT;
		snprintf(mthm_bt_last, sizeof(mthm_bt_last),
		    "recovery required: resume without firmware image %s",
		    MTHM_BT_FW_IMAGE);
	} else {
		mthm_bt_usb_open(&u, &t, dev, sc->udev,
		    MTHM_BT_USB_TIMEOUT_MS, false);
		u.stop = &sc->down;
		mthm_bt_begin(&s, &t, &res, MTHM_BT_START_BUDGET_US);
		error = mthm_bt_image_parse(&img, fw->data, fw->datasize,
		    &res);
		if (error == 0)
			error = mthm_bt_resume(&s, &img);
		sc->func = error == 0 ? MTHM_BT_FUNC_ON :
		    MTHM_BT_FUNC_UNKNOWN;
		if (error == 0 && res.downloaded != 0)
			device_printf(dev, "resume: %u sections sent again, "
			    "%u fragments\n", res.downloaded, res.fragments);
		if (error != 0)
			snprintf(mthm_bt_last, sizeof(mthm_bt_last),
			    "recovery required: resume failed, error %d: %s",
			    error, res.errmsg);
	}
	serror = atomic_load_bool(&sc->down) ? ENXIO :
	    mthm_bt_usb_super(dev, &device_resume_desc);
	if (error == 0 && serror != 0)
		snprintf(mthm_bt_last, sizeof(mthm_bt_last),
		    "recovery required: controller resume failed, error %d",
		    serror);
	if (error == 0 && serror == 0)
		mthm_coex_bt_state(sc->chip, true);
	else
		device_printf(dev, "bluetooth %s\n", mthm_bt_last);
	bus_topo_lock();
	sc->resuming = false;
	wakeup(&sc->resuming);
	bus_topo_unlock();
	return (error != 0 ? error : serror);
}

static device_method_t mthm_bt_methods[] = {
	DEVMETHOD(device_probe,		mthm_bt_usb_probe),
	DEVMETHOD(device_attach,	mthm_bt_usb_attach),
	DEVMETHOD(device_detach,	mthm_bt_usb_detach),
	DEVMETHOD(device_suspend,	mthm_bt_usb_suspend),
	DEVMETHOD(device_resume,	mthm_bt_usb_resume),
	DEVMETHOD(device_shutdown,	mthm_bt_usb_shutdown),
	DEVMETHOD_END
};

static driver_t mthm_bt_driver = {
	.name = "ubt",
	.methods = mthm_bt_methods,
	.baseclasses = mthm_bt_baseclasses,
};

static bool
mthm_bt_has_method(driver_t *drv, kobjop_desc_t desc)
{
	kobj_method_t *m;

	for (m = drv->methods; m != NULL && m->desc != NULL; m++)
		if (m->desc == desc)
			return (true);
	return (false);
}

static driver_t *
mthm_bt_find_ubt(devclass_t bus)
{
	driver_t **list, *drv, *found;
	int count, i, n;

	if (devclass_get_drivers(bus, &list, &count) != 0)
		return (NULL);
	found = NULL;
	for (i = 0, n = 0; i < count; i++) {
		drv = list[i];
		if (drv != &mthm_bt_driver &&
		    strcmp(drv->name, mthm_bt_driver.name) == 0 &&
		    drv->baseclasses == NULL &&
		    mthm_bt_has_method(drv, &device_attach_desc) &&
		    mthm_bt_has_method(drv, &device_detach_desc)) {
			found = drv;
			n++;
		}
	}
	free(list, M_TEMP);
	if (n > 1) {
		printf("mthm_bt: %d ng_ubt(4) candidates\n", n);
		return (NULL);
	}
	return (found);
}

static void
mthm_bt_mountroot(void *arg __unused)
{
	if (mthm_bt_nofw_preroot)
		usb_needs_explore_all();
	mthm_bt_nofw_preroot = false;
}

static int
mthm_bt_modevent(module_t mod __unused, int what, void *arg __unused)
{
	devclass_t bus;
	driver_t *ubt;
	int error;

	bus = devclass_find("uhub");
	if (bus == NULL)
		return (ENXIO);
	error = 0;
	bus_topo_lock();
	switch (what) {
	case MOD_LOAD:
		ubt = mthm_bt_find_ubt(bus);
		if (ubt == NULL) {
			printf("mthm_bt: no usable ng_ubt(4) driver\n");
			error = ENXIO;
			break;
		}
		mthm_bt_baseclasses[0] = ubt;
		mthm_bt_sc_off = roundup2(ubt->size, sizeof(uint64_t) * 2);
		mthm_bt_driver.size = mthm_bt_sc_off +
		    sizeof(struct mthm_bt_softc);
		mthm_bt_mountroot_tag = EVENTHANDLER_REGISTER(mountroot,
		    mthm_bt_mountroot, NULL, EVENTHANDLER_PRI_ANY);
		error = devclass_add_driver(bus, &mthm_bt_driver,
		    BUS_PASS_DEFAULT, NULL);
		mthm_bt_registered = error == 0;
		break;
	case MOD_UNLOAD:
		if (mthm_bt_registered)
			error = devclass_delete_driver(bus, &mthm_bt_driver);
		if (error != 0)
			break;
		mthm_bt_registered = false;
		if (mthm_bt_mountroot_tag != NULL)
			EVENTHANDLER_DEREGISTER(mountroot,
			    mthm_bt_mountroot_tag);
		mthm_bt_mountroot_tag = NULL;
		break;
	default:
		error = EOPNOTSUPP;
		break;
	}
	bus_topo_unlock();
	return (error);
}

static moduledata_t mthm_bt_mod = {
	.name = "mthm_bt",
	.evhand = mthm_bt_modevent,
};

DECLARE_MODULE(mthm_bt, mthm_bt_mod, SI_SUB_DRIVERS, SI_ORDER_ANY);
MODULE_VERSION(mthm_bt, 1);
MODULE_DEPEND(mthm_bt, ng_ubt, NG_BLUETOOTH_VERSION, NG_BLUETOOTH_VERSION,
    NG_BLUETOOTH_VERSION);
MODULE_DEPEND(mthm_bt, usb, 1, 1, 1);
MODULE_DEPEND(mthm_bt, firmware, 1, 1, 1);
MODULE_DEPEND(mthm_bt, mtfm7925fw_fw, 1, 1, 1);
MODULE_DEPEND(mthm_bt, kwx_chip, 1, 1, 1);
USB_PNP_HOST_INFO(mthm_bt_devs);
