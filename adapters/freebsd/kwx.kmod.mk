# SPDX-License-Identifier: BSD-2-Clause
#
# Common paths for the FreeBSD modules. Include before <bsd.kmod.mk>.
KWXTOP=	${.CURDIR}/../../..
CFLAGS+=	-I${KWXTOP} -I${KWXTOP}/include

.if defined(KWX_STATEMACHINE)
.PATH:	${KWXTOP}/contrib/libstatemachines/src
CFLAGS+=	-DSTATE_MACHINE_FREESTANDING -I${KWXTOP}/include/kwx \
		-I${KWXTOP}/contrib/libstatemachines/include
SRCS+=	state_machine.c
.endif
