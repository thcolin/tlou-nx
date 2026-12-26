// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <switch/crypto/sha1.h>
#define CC_SHA1_DIGEST_LENGTH 20
typedef Sha1Context CC_SHA1_CTX;
#define CC_SHA1_Init(c) sha1ContextCreate(c)
#define CC_SHA1_Update(c, d, n) sha1ContextUpdate(c, d, n)
#define CC_SHA1_Final(h, c) sha1ContextGetHash(c, h)
