KMOD=	kwx_chip
SRCS=	kwx_chip.c kwx_coex.c
KWX_STATEMACHINE=	yes
.include "../kwx.kmod.mk"

.PATH:	${KWXTOP}/core/chip ${KWXTOP}/core/coexistence
CFLAGS+=	-DKWX_CHIP_KLD

EXPORT_SYMS=	kwx_chip_get kwx_chip_put kwx_chip_coex \
		kwx_chip_register kwx_chip_unregister \
		kwx_coex_backend_set kwx_coex_backend_clear kwx_coex_event \
		kwx_coex_poll kwx_coex_view_get kwx_coex_describe \
		kwx_coex_state_name kwx_coex_event_name \
		kwx_coex_sysctl_attach

.include <bsd.kmod.mk>
