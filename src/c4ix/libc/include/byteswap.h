// byteswap.h -- a value's bytes the other way round

#ifndef __C4IX_BYTESWAP_H
#define __C4IX_BYTESWAP_H 1

#define bswap_16(x) ((unsigned short)((((x) >> 8) & 255) | (((x) & 255) << 8)))
#define bswap_32(x) ((unsigned int)((((x) >> 24) & 255) | (((x) >> 8) & 65280) | (((x) & 65280) << 8) | (((x) & 255) << 24)))
#define bswap_64(x) ((((unsigned long long)bswap_32((unsigned int)(x))) << 32) | (unsigned long long)bswap_32((unsigned int)((unsigned long long)(x) >> 32)))

#endif
