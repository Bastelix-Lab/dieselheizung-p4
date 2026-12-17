#pragma once
#include <arpa/inet.h>
#define IP4_ADDR(p,a,b,c,d) ((p)->addr=htonl(((uint32_t)(a)<<24)|((uint32_t)(b)<<16)|((uint32_t)(c)<<8)|(d)))
#define IPSTR "%u.%u.%u.%u"
#define IP2STR(p) ((unsigned char*)&((p)->addr))[0],((unsigned char*)&((p)->addr))[1],((unsigned char*)&((p)->addr))[2],((unsigned char*)&((p)->addr))[3]
