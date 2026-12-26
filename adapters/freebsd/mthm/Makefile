KMOD=	mthm
SRCS=	mthm_net80211.c mthm_pci.c
SRCS+=	mthm_coex.c fw.c hw.c life.c mac.c mcu.c rx.c rxd.c tx.c txd.c
KWX_STATEMACHINE=	yes
.include "../kwx.kmod.mk"

MT=	${KWXTOP}/vendors/mediatek
.PATH:	${MT}/mt792x ${MT}/coexistence
CFLAGS+=	-I${MT}/mt792x -I${MT}/coexistence

SRCS+=	device_if.h bus_if.h pci_if.h opt_wlan.h

.include <bsd.kmod.mk>
