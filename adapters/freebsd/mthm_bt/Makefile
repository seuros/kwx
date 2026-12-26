KMOD=	mthm_bt
SRCS=	mthm_bt_usb.c bt.c
.include "../kwx.kmod.mk"

.PATH:	${KWXTOP}/vendors/mediatek/bluetooth
SRCS+=	device_if.h bus_if.h usbdevs.h opt_usb.h

.include <bsd.kmod.mk>
