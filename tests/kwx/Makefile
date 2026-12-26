KWXTOP=	${.CURDIR}/../..

.PATH:	${KWXTOP}/core/chip ${KWXTOP}/core/coexistence \
	${KWXTOP}/contrib/libstatemachines/src

PROG=	test_chip
SRCS=	test_chip.c kwx_chip.c kwx_coex.c state_machine.c
MAN=
CFLAGS+=	-I${KWXTOP}/include -I${KWXTOP}/include/kwx \
		-I${KWXTOP}/contrib/libstatemachines/include
LDADD=	-lsbuf

.include <bsd.prog.mk>
