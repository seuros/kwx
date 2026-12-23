KWXTOP=	${.CURDIR}/../..

.PATH:	${KWXTOP}/drivers/mthm/bt

PROGS=	test_bt test_rxd test_txd
SRCS.test_bt=	test_bt.c mthm_bt.c
MAN=
CFLAGS+=	-I${KWXTOP}

.include <bsd.progs.mk>
