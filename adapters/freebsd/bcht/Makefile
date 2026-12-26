KMOD=	bcht
SRCS=	bcht_bhnd.c bcht_net80211.c
SRCS+=	bcht_coex.c core.c life.c phy.c rx.c tables.c tx.c
SRCS+=	kwx_chip.c kwx_coex.c
KWX_STATEMACHINE=	yes
.include "../kwx.kmod.mk"

BC=	${KWXTOP}/vendors/broadcom
.PATH:	${BC}/softmac/d11 ${BC}/softmac/phy/ht ${BC}/coexistence \
	${KWXTOP}/core/chip ${KWXTOP}/core/coexistence
CFLAGS+=	-I${BC}/softmac/d11 -I${BC}/softmac/phy/ht

SRCS+=	device_if.h bus_if.h pci_if.h gpio_if.h opt_wlan.h
SRCS+=	bhnd_bus_if.h bhnd_chipc_if.h bhnd_nvram_if.h bhnd_pmu_if.h

.include <bsd.kmod.mk>
