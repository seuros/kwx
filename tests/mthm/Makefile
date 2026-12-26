KWXTOP=	${.CURDIR}/../..

.PATH:	${KWXTOP}/vendors/mediatek/bluetooth

PROGS=	test_bt test_rxd test_txd
SRCS.test_bt=	test_bt.c bt.c
MAN=
CFLAGS+=	-I${KWXTOP}

.include <bsd.progs.mk>
