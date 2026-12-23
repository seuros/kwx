KWXTOP=	${.CURDIR}/../../..

.PATH:	${.CURDIR} ${KWXTOP}/drivers/mthm/bt

KMOD=	mthm_bt
SRCS=	mthm_bt_usb.c mthm_bt.c
SRCS+=	device_if.h bus_if.h usbdevs.h opt_usb.h

CFLAGS+=	-I${KWXTOP}

.include <bsd.kmod.mk>
