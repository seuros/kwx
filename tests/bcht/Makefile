# SPDX-License-Identifier: BSD-2-Clause

KWXTOP=	${.CURDIR}/../..
SOFTMAC=	${KWXTOP}/vendors/broadcom/softmac
.PATH:	${SOFTMAC}/phy/ht

PROG=	test_tables
SRCS=	test_tables.c tables.c
MAN=
CFLAGS+=	-I${SOFTMAC}/d11 -I${SOFTMAC}/phy/ht

.include <bsd.prog.mk>
