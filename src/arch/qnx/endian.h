/*
 * QNX has no <endian.h>. The htobe16(), be32toh() and related functions
 * the library uses are declared in <net/netbyte.h>.
 */
#pragma once

#include <net/netbyte.h>
