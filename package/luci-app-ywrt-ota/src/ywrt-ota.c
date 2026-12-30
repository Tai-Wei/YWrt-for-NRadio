#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "ota_secrets.h"

#ifndef YWRT_OTA_DIR
#define YWRT_OTA_DIR "/tmp/ywrt-ota"
#endif
#ifndef PATH_BOARD
#define PATH_BOARD "/tmp/sysinfo/board_name"
#endif
#ifndef PATH_OSRELEASE
#define PATH_OSRELEASE "/etc/os-release"
#endif
#ifndef PATH_HOSTNAME
#define PATH_HOSTNAME "/proc/sys/kernel/hostname"
#endif
#ifndef PATH_NETDIR
#define PATH_NETDIR "/sys/class/net"
#endif
#ifndef CMD_FETCH
#define CMD_FETCH "/bin/uclient-fetch"
#endif
#ifndef CMD_SYSUPGRADE
#define CMD_SYSUPGRADE "/sbin/sysupgrade"
#endif

#define DIR YWRT_OTA_DIR
#define F_CHECK DIR "/check.json"
#define F_CHECK_MAC DIR "/check.mac"
#define F_STATE DIR "/status.json"
#define F_STATE_MAC DIR "/status.mac"
#define F_FW DIR "/fw.img"
#define F_FLASH_LOG DIR "/flash.log"

#define FW_PATH_PREFIX "/ywrt/fw/"

typedef struct {
	char *p;
	size_t len;
	size_t cap;
} sbuf;

static void sb_init(sbuf *b)
{
	b->cap = 128;
	b->len = 0;
	b->p = (char *)malloc(b->cap);
	if (b->p)
		b->p[0] = 0;
}

static void sb_free(sbuf *b)
{
	free(b->p);
	b->p = NULL;
	b->len = b->cap = 0;
}

static void sb_reserve(sbuf *b, size_t extra)
{
	if (!b->p)
		return;
	if (b->len + extra + 1 <= b->cap)
		return;
	size_t nc = b->cap ? b->cap : 128;
	while (nc < b->len + extra + 1)
		nc *= 2;
	char *np = (char *)realloc(b->p, nc);
	if (!np) {
		free(b->p);
		b->p = NULL;
		b->cap = b->len = 0;
		return;
	}
	b->p = np;
	b->cap = nc;
}

static void sb_addn(sbuf *b, const char *s, size_t n)
{
	sb_reserve(b, n);
	if (!b->p)
		return;
	memcpy(b->p + b->len, s, n);
	b->len += n;
	b->p[b->len] = 0;
}

static void sb_puts(sbuf *b, const char *s)
{
	if (s)
		sb_addn(b, s, strlen(s));
}

static void sb_putc(sbuf *b, char c)
{
	sb_addn(b, &c, 1);
}

static void sb_printf(sbuf *b, const char *fmt, ...)
{
	char tmp[512];
	va_list ap;
	int n;
	va_start(ap, fmt);
	n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);
	if (n > 0)
		sb_addn(b, tmp, (size_t)n < sizeof(tmp) ? (size_t)n : sizeof(tmp) - 1);
}

static void sb_json_str(sbuf *b, const char *s)
{
	const unsigned char *q;
	sb_putc(b, '"');
	if (!s)
		s = "";
	for (q = (const unsigned char *)s; *q; q++) {
		unsigned char c = *q;
		if (c == '"')
			sb_puts(b, "\\\"");
		else if (c == '\\')
			sb_puts(b, "\\\\");
		else if (c == '\n')
			sb_puts(b, "\\n");
		else if (c == '\r')
			sb_puts(b, "\\r");
		else if (c == '\t')
			sb_puts(b, "\\t");
		else if (c < 0x20) {
			char t[8];
			snprintf(t, sizeof(t), "\\u%04x", c);
			sb_puts(b, t);
		}
		else
			sb_putc(b, (char)c);
	}
	sb_putc(b, '"');
}

static void add_kv_str(sbuf *b, const char *k, const char *v)
{
	sb_putc(b, ',');
	sb_json_str(b, k);
	sb_putc(b, ':');
	sb_json_str(b, v ? v : "");
}

static void add_kv_int(sbuf *b, const char *k, long long v)
{
	sb_putc(b, ',');
	sb_json_str(b, k);
	sb_putc(b, ':');
	sb_printf(b, "%lld", v);
}

static void add_kv_bool(sbuf *b, const char *k, int v)
{
	sb_putc(b, ',');
	sb_json_str(b, k);
	sb_putc(b, ':');
	sb_puts(b, v ? "true" : "false");
}

static const uint32_t K256[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

typedef struct {
	uint32_t h[8];
	uint64_t bits;
	unsigned char buf[64];
	size_t n;
} sha256_ctx;

static uint32_t rotr32(uint32_t x, unsigned n)
{
	return (x >> n) | (x << (32 - n));
}

static void sha256_init(sha256_ctx *c)
{
	c->h[0] = 0x6a09e667; c->h[1] = 0xbb67ae85;
	c->h[2] = 0x3c6ef372; c->h[3] = 0xa54ff53a;
	c->h[4] = 0x510e527f; c->h[5] = 0x9b05688c;
	c->h[6] = 0x1f83d9ab; c->h[7] = 0x5be0cd19;
	c->bits = 0;
	c->n = 0;
}

static void sha256_block(sha256_ctx *c, const unsigned char *p)
{
	uint32_t w[64], a, b, cc, d, e, f, g, h, t1, t2;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) |
			((uint32_t)p[i * 4 + 2] << 8) | (uint32_t)p[i * 4 + 3];
	for (i = 16; i < 64; i++) {
		uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
		uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	a = c->h[0]; b = c->h[1]; cc = c->h[2]; d = c->h[3];
	e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
	for (i = 0; i < 64; i++) {
		uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
		uint32_t ch = (e & f) ^ ((~e) & g);
		uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
		uint32_t maj = (a & b) ^ (a & cc) ^ (b & cc);
		t1 = h + S1 + ch + K256[i] + w[i];
		t2 = S0 + maj;
		h = g; g = f; f = e; e = d + t1;
		d = cc; cc = b; b = a; a = t1 + t2;
	}
	c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d;
	c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_update(sha256_ctx *c, const void *data, size_t len)
{
	const unsigned char *p = (const unsigned char *)data;
	c->bits += (uint64_t)len * 8;
	while (len > 0) {
		size_t take = 64 - c->n;
		if (take > len)
			take = len;
		memcpy(c->buf + c->n, p, take);
		c->n += take;
		p += take;
		len -= take;
		if (c->n == 64) {
			sha256_block(c, c->buf);
			c->n = 0;
		}
	}
}

static void sha256_final(sha256_ctx *c, unsigned char out[32])
{
	uint64_t bits = c->bits;
	unsigned char pad = 0x80;
	unsigned char lenb[8];
	int i;

	sha256_update(c, &pad, 1);
	pad = 0;
	while (c->n != 56)
		sha256_update(c, &pad, 1);
	for (i = 0; i < 8; i++)
		lenb[i] = (unsigned char)(bits >> (56 - 8 * i));
	sha256_update(c, lenb, 8);
	for (i = 0; i < 8; i++) {
		out[i * 4] = (unsigned char)(c->h[i] >> 24);
		out[i * 4 + 1] = (unsigned char)(c->h[i] >> 16);
		out[i * 4 + 2] = (unsigned char)(c->h[i] >> 8);
		out[i * 4 + 3] = (unsigned char)(c->h[i]);
	}
}

static void sha256_buf(const void *data, size_t len, unsigned char out[32])
{
	sha256_ctx c;
	sha256_init(&c);
	sha256_update(&c, data, len);
	sha256_final(&c, out);
}

static void hmac_sha256(const unsigned char *key, size_t klen,
			const void *msg, size_t mlen, unsigned char out[32])
{
	unsigned char k[64], ip[64], op[64], ih[32];
	sha256_ctx c;
	size_t i;

	memset(k, 0, sizeof(k));
	if (klen > 64)
		sha256_buf(key, klen, k);
	else
		memcpy(k, key, klen);
	for (i = 0; i < 64; i++) {
		ip[i] = k[i] ^ 0x36;
		op[i] = k[i] ^ 0x5c;
	}
	sha256_init(&c);
	sha256_update(&c, ip, 64);
	sha256_update(&c, msg, mlen);
	sha256_final(&c, ih);
	sha256_init(&c);
	sha256_update(&c, op, 64);
	sha256_update(&c, ih, 32);
	sha256_final(&c, out);
}

static void to_hex(const unsigned char *d, size_t n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	size_t i;
	for (i = 0; i < n; i++) {
		out[i * 2] = hx[d[i] >> 4];
		out[i * 2 + 1] = hx[d[i] & 15];
	}
	out[n * 2] = 0;
}

static int from_hex32(const char *hex, unsigned char out[32])
{
	size_t i;
	if (!hex || strlen(hex) < 64)
		return -1;
	for (i = 0; i < 64; i++) {
		char c = hex[i];
		int v;
		if (c >= '0' && c <= '9')
			v = c - '0';
		else if (c >= 'a' && c <= 'f')
			v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			v = c - 'A' + 10;
		else
			return -1;
		if ((i & 1) == 0)
			out[i / 2] = (unsigned char)(v << 4);
		else
			out[i / 2] |= (unsigned char)v;
	}
	return 0;
}

typedef struct {
	uint32_t a, b, c, d;
	uint64_t len;
	unsigned char buf[64];
	size_t n;
} md5_ctx;

static const uint32_t MD5_K[64] = {
	0xd76aa478U, 0xe8c7b756U, 0x242070dbU, 0xc1bdceeeU,
	0xf57c0fafU, 0x4787c62aU, 0xa8304613U, 0xfd469501U,
	0x698098d8U, 0x8b44f7afU, 0xffff5bb1U, 0x895cd7beU,
	0x6b901122U, 0xfd987193U, 0xa679438eU, 0x49b40821U,
	0xf61e2562U, 0xc040b340U, 0x265e5a51U, 0xe9b6c7aaU,
	0xd62f105dU, 0x02441453U, 0xd8a1e681U, 0xe7d3fbc8U,
	0x21e1cde6U, 0xc33707d6U, 0xf4d50d87U, 0x455a14edU,
	0xa9e3e905U, 0xfcefa3f8U, 0x676f02d9U, 0x8d2a4c8aU,
	0xfffa3942U, 0x8771f681U, 0x6d9d6122U, 0xfde5380cU,
	0xa4beea44U, 0x4bdecfa9U, 0xf6bb4b60U, 0xbebfbc70U,
	0x289b7ec6U, 0xeaa127faU, 0xd4ef3085U, 0x04881d05U,
	0xd9d4d039U, 0xe6db99e5U, 0x1fa27cf8U, 0xc4ac5665U,
	0xf4292244U, 0x432aff97U, 0xab9423a7U, 0xfc93a039U,
	0x655b59c3U, 0x8f0ccc92U, 0xffeff47dU, 0x85845dd1U,
	0x6fa87e4fU, 0xfe2ce6e0U, 0xa3014314U, 0x4e0811a1U,
	0xf7537e82U, 0xbd3af235U, 0x2ad7d2bbU, 0xeb86d391U
};

static const unsigned char MD5_S[64] = {
	7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
	5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
	4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
	6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
};

static uint32_t rol32(uint32_t x, unsigned n)
{
	return (x << n) | (x >> (32 - n));
}

static void md5_init(md5_ctx *c)
{
	c->a = 0x67452301U;
	c->b = 0xefcdab89U;
	c->c = 0x98badcfeU;
	c->d = 0x10325476U;
	c->len = 0;
	c->n = 0;
}

static void md5_block(md5_ctx *c, const unsigned char *p)
{
	uint32_t m[16], a = c->a, b = c->b, cc = c->c, d = c->d;
	uint32_t f, g, tmp;
	int i;

	for (i = 0; i < 16; i++)
		m[i] = (uint32_t)p[4 * i] | ((uint32_t)p[4 * i + 1] << 8) |
		       ((uint32_t)p[4 * i + 2] << 16) | ((uint32_t)p[4 * i + 3] << 24);
	for (i = 0; i < 64; i++) {
		if (i < 16) {
			f = (b & cc) | (~b & d);
			g = (uint32_t)i;
		} else if (i < 32) {
			f = (d & b) | (~d & cc);
			g = (uint32_t)(5 * i + 1) & 15U;
		} else if (i < 48) {
			f = b ^ cc ^ d;
			g = (uint32_t)(3 * i + 5) & 15U;
		} else {
			f = cc ^ (b | ~d);
			g = (uint32_t)(7 * i) & 15U;
		}
		tmp = d;
		d = cc;
		cc = b;
		b = b + rol32(a + f + MD5_K[i] + m[g], MD5_S[i]);
		a = tmp;
	}
	c->a += a;
	c->b += b;
	c->c += cc;
	c->d += d;
}

static void md5_update(md5_ctx *c, const void *data, size_t len)
{
	const unsigned char *p = (const unsigned char *)data;

	c->len += len;
	if (c->n) {
		size_t need = 64 - c->n;
		if (len < need) {
			memcpy(c->buf + c->n, p, len);
			c->n += len;
			return;
		}
		memcpy(c->buf + c->n, p, need);
		md5_block(c, c->buf);
		p += need;
		len -= need;
		c->n = 0;
	}
	while (len >= 64) {
		md5_block(c, p);
		p += 64;
		len -= 64;
	}
	if (len) {
		memcpy(c->buf, p, len);
		c->n = len;
	}
}

static void md5_final(md5_ctx *c, unsigned char out[16])
{
	uint64_t bits = c->len * 8;
	unsigned char pad = 0x80, lenb[8];
	size_t padlen = (c->n < 56) ? (56 - c->n) : (120 - c->n);
	int i;

	md5_update(c, &pad, 1);
	if (padlen > 1) {
		unsigned char zbuf[64];
		memset(zbuf, 0, sizeof(zbuf));
		md5_update(c, zbuf, padlen - 1);
	}
	for (i = 0; i < 8; i++)
		lenb[i] = (unsigned char)(bits >> (8 * i));
	md5_update(c, lenb, 8);
	for (i = 0; i < 4; i++) {
		out[i] = (unsigned char)(c->a >> (8 * i));
		out[4 + i] = (unsigned char)(c->b >> (8 * i));
		out[8 + i] = (unsigned char)(c->c >> (8 * i));
		out[12 + i] = (unsigned char)(c->d >> (8 * i));
	}
}

static int md5_file_hex(const char *path, char hex[33])
{
	int fd = open(path, O_RDONLY | O_NOFOLLOW);
	md5_ctx c;
	unsigned char buf[4096], d[16];
	ssize_t r;

	if (fd < 0)
		return -1;
	md5_init(&c);
	while ((r = read(fd, buf, sizeof(buf))) > 0)
		md5_update(&c, buf, (size_t)r);
	close(fd);
	if (r < 0)
		return -1;
	md5_final(&c, d);
	to_hex(d, 16, hex);
	return 0;
}

typedef struct {
	uint64_t h[8];
	uint64_t len_lo, len_hi;
	unsigned char buf[128];
	size_t n;
} sha512_ctx;

static const uint64_t SHA512_K[80] = {
	0x428a2f98d728ae22ULL, 0x7137449123ef65cdULL,
	0xb5c0fbcfec4d3b2fULL, 0xe9b5dba58189dbbcULL,
	0x3956c25bf348b538ULL, 0x59f111f1b605d019ULL,
	0x923f82a4af194f9bULL, 0xab1c5ed5da6d8118ULL,
	0xd807aa98a3030242ULL, 0x12835b0145706fbeULL,
	0x243185be4ee4b28cULL, 0x550c7dc3d5ffb4e2ULL,
	0x72be5d74f27b896fULL, 0x80deb1fe3b1696b1ULL,
	0x9bdc06a725c71235ULL, 0xc19bf174cf692694ULL,
	0xe49b69c19ef14ad2ULL, 0xefbe4786384f25e3ULL,
	0x0fc19dc68b8cd5b5ULL, 0x240ca1cc77ac9c65ULL,
	0x2de92c6f592b0275ULL, 0x4a7484aa6ea6e483ULL,
	0x5cb0a9dcbd41fbd4ULL, 0x76f988da831153b5ULL,
	0x983e5152ee66dfabULL, 0xa831c66d2db43210ULL,
	0xb00327c898fb213fULL, 0xbf597fc7beef0ee4ULL,
	0xc6e00bf33da88fc2ULL, 0xd5a79147930aa725ULL,
	0x06ca6351e003826fULL, 0x142929670a0e6e70ULL,
	0x27b70a8546d22ffcULL, 0x2e1b21385c26c926ULL,
	0x4d2c6dfc5ac42aedULL, 0x53380d139d95b3dfULL,
	0x650a73548baf63deULL, 0x766a0abb3c77b2a8ULL,
	0x81c2c92e47edaee6ULL, 0x92722c851482353bULL,
	0xa2bfe8a14cf10364ULL, 0xa81a664bbc423001ULL,
	0xc24b8b70d0f89791ULL, 0xc76c51a30654be30ULL,
	0xd192e819d6ef5218ULL, 0xd69906245565a910ULL,
	0xf40e35855771202aULL, 0x106aa07032bbd1b8ULL,
	0x19a4c116b8d2d0c8ULL, 0x1e376c085141ab53ULL,
	0x2748774cdf8eeb99ULL, 0x34b0bcb5e19b48a8ULL,
	0x391c0cb3c5c95a63ULL, 0x4ed8aa4ae3418acbULL,
	0x5b9cca4f7763e373ULL, 0x682e6ff3d6b2b8a3ULL,
	0x748f82ee5defb2fcULL, 0x78a5636f43172f60ULL,
	0x84c87814a1f0ab72ULL, 0x8cc702081a6439ecULL,
	0x90befffa23631e28ULL, 0xa4506cebde82bde9ULL,
	0xbef9a3f7b2c67915ULL, 0xc67178f2e372532bULL,
	0xca273eceea26619cULL, 0xd186b8c721c0c207ULL,
	0xeada7dd6cde0eb1eULL, 0xf57d4f7fee6ed178ULL,
	0x06f067aa72176fbaULL, 0x0a637dc5a2c898a6ULL,
	0x113f9804bef90daeULL, 0x1b710b35131c471bULL,
	0x28db77f523047d84ULL, 0x32caab7b40c72493ULL,
	0x3c9ebe0a15c9bebcULL, 0x431d67c49c100d4cULL,
	0x4cc5d4becb3e42b6ULL, 0x597f299cfc657e2aULL,
	0x5fcb6fab3ad6faecULL, 0x6c44198c4a475817ULL
};

static uint64_t rotr64(uint64_t x, unsigned n)
{
	return (x >> n) | (x << (64 - n));
}

static void sha512_init(sha512_ctx *c)
{
	c->h[0] = 0x6a09e667f3bcc908ULL;
	c->h[1] = 0xbb67ae8584caa73bULL;
	c->h[2] = 0x3c6ef372fe94f82bULL;
	c->h[3] = 0xa54ff53a5f1d36f1ULL;
	c->h[4] = 0x510e527fade682d1ULL;
	c->h[5] = 0x9b05688c2b3e6c1fULL;
	c->h[6] = 0x1f83d9abfb41bd6bULL;
	c->h[7] = 0x5be0cd19137e2179ULL;
	c->len_lo = 0;
	c->len_hi = 0;
	c->n = 0;
}

static void sha512_block(sha512_ctx *c, const unsigned char *p)
{
	uint64_t w[80], a, b, cc, d, e, f, g, h, t1, t2;
	int i;

	for (i = 0; i < 16; i++)
		w[i] = ((uint64_t)p[8 * i] << 56) | ((uint64_t)p[8 * i + 1] << 48) |
		       ((uint64_t)p[8 * i + 2] << 40) | ((uint64_t)p[8 * i + 3] << 32) |
		       ((uint64_t)p[8 * i + 4] << 24) | ((uint64_t)p[8 * i + 5] << 16) |
		       ((uint64_t)p[8 * i + 6] << 8) | (uint64_t)p[8 * i + 7];
	for (i = 16; i < 80; i++) {
		uint64_t s0 = rotr64(w[i - 15], 1) ^ rotr64(w[i - 15], 8) ^ (w[i - 15] >> 7);
		uint64_t s1 = rotr64(w[i - 2], 19) ^ rotr64(w[i - 2], 61) ^ (w[i - 2] >> 6);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	a = c->h[0];
	b = c->h[1];
	cc = c->h[2];
	d = c->h[3];
	e = c->h[4];
	f = c->h[5];
	g = c->h[6];
	h = c->h[7];
	for (i = 0; i < 80; i++) {
		uint64_t s1 = rotr64(e, 14) ^ rotr64(e, 18) ^ rotr64(e, 41);
		uint64_t ch = (e & f) ^ (~e & g);
		uint64_t s0 = rotr64(a, 28) ^ rotr64(a, 34) ^ rotr64(a, 39);
		uint64_t maj = (a & b) ^ (a & cc) ^ (b & cc);
		t1 = h + s1 + ch + SHA512_K[i] + w[i];
		t2 = s0 + maj;
		h = g;
		g = f;
		f = e;
		e = d + t1;
		d = cc;
		cc = b;
		b = a;
		a = t1 + t2;
	}
	c->h[0] += a;
	c->h[1] += b;
	c->h[2] += cc;
	c->h[3] += d;
	c->h[4] += e;
	c->h[5] += f;
	c->h[6] += g;
	c->h[7] += h;
}

static void sha512_update(sha512_ctx *c, const void *data, size_t len)
{
	const unsigned char *p = (const unsigned char *)data;
	uint64_t old = c->len_lo;

	c->len_lo += (uint64_t)len;
	if (c->len_lo < old)
		c->len_hi++;
	if (c->n) {
		size_t need = 128 - c->n;
		if (len < need) {
			memcpy(c->buf + c->n, p, len);
			c->n += len;
			return;
		}
		memcpy(c->buf + c->n, p, need);
		sha512_block(c, c->buf);
		p += need;
		len -= need;
		c->n = 0;
	}
	while (len >= 128) {
		sha512_block(c, p);
		p += 128;
		len -= 128;
	}
	if (len) {
		memcpy(c->buf, p, len);
		c->n = len;
	}
}

static void sha512_final(sha512_ctx *c, unsigned char out[64])
{
	uint64_t bits_lo = c->len_lo << 3;
	uint64_t bits_hi = (c->len_hi << 3) | (c->len_lo >> 61);
	unsigned char pad = 0x80, zero = 0, lenb[16];
	int i;

	sha512_update(c, &pad, 1);
	while (c->n != 112)
		sha512_update(c, &zero, 1);
	for (i = 0; i < 8; i++)
		lenb[i] = (unsigned char)(bits_hi >> (56 - 8 * i));
	for (i = 0; i < 8; i++)
		lenb[8 + i] = (unsigned char)(bits_lo >> (56 - 8 * i));
	sha512_update(c, lenb, 16);
	for (i = 0; i < 8; i++) {
		out[8 * i] = (unsigned char)(c->h[i] >> 56);
		out[8 * i + 1] = (unsigned char)(c->h[i] >> 48);
		out[8 * i + 2] = (unsigned char)(c->h[i] >> 40);
		out[8 * i + 3] = (unsigned char)(c->h[i] >> 32);
		out[8 * i + 4] = (unsigned char)(c->h[i] >> 24);
		out[8 * i + 5] = (unsigned char)(c->h[i] >> 16);
		out[8 * i + 6] = (unsigned char)(c->h[i] >> 8);
		out[8 * i + 7] = (unsigned char)(c->h[i]);
	}
}

typedef int64_t fe[16];

static void fe_copy(fe r, const fe a)
{
	int i;
	for (i = 0; i < 16; i++)
		r[i] = a[i];
}

static void fe_add(fe o, const fe a, const fe b)
{
	int i;
	for (i = 0; i < 16; i++)
		o[i] = a[i] + b[i];
}

static void fe_sub(fe o, const fe a, const fe b)
{
	int i;
	for (i = 0; i < 16; i++)
		o[i] = a[i] - b[i];
}

static void fe_carry(fe o)
{
	int i;
	int64_t c;

	for (i = 0; i < 16; i++) {
		o[i] += (1LL << 16);
		c = o[i] >> 16;
		o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
		o[i] -= c << 16;
	}
}

static void fe_sel(fe p, fe q, int b)
{
	int64_t t, i, c = ~(b - 1);

	for (i = 0; i < 16; i++) {
		t = c & (p[i] ^ q[i]);
		p[i] ^= t;
		q[i] ^= t;
	}
}

static void fe_mul(fe o, const fe a, const fe b)
{
	int64_t t[31];
	int i, j;

	memset(t, 0, sizeof(t));
	for (i = 0; i < 16; i++)
		for (j = 0; j < 16; j++)
			t[i + j] += a[i] * b[j];
	for (i = 0; i < 15; i++)
		t[i] += 38 * t[i + 16];
	for (i = 0; i < 16; i++)
		o[i] = t[i];
	fe_carry(o);
	fe_carry(o);
}

static void fe_sq(fe o, const fe a)
{
	fe_mul(o, a, a);
}

static void fe_pack(unsigned char *o, const fe n)
{
	fe m, t;
	int i, j, b;

	fe_copy(t, n);
	fe_carry(t);
	fe_carry(t);
	fe_carry(t);
	for (j = 0; j < 2; j++) {
		m[0] = t[0] - 0xffed;
		for (i = 1; i < 15; i++) {
			m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
			m[i - 1] &= 0xffff;
		}
		m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
		b = (int)((m[15] >> 16) & 1);
		m[14] &= 0xffff;
		fe_sel(t, m, 1 - b);
	}
	for (i = 0; i < 16; i++) {
		o[2 * i] = (unsigned char)(t[i] & 0xff);
		o[2 * i + 1] = (unsigned char)(t[i] >> 8);
	}
}

static int fe_neq(const fe a, const fe b)
{
	unsigned char c[32], d[32];

	fe_pack(c, a);
	fe_pack(d, b);
	return memcmp(c, d, 32) != 0;
}

static int fe_par(const fe a)
{
	unsigned char d[32];

	fe_pack(d, a);
	return d[0] & 1;
}

static void fe_unpack(fe o, const unsigned char *n)
{
	int i;

	for (i = 0; i < 16; i++)
		o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
	o[15] &= 0x7fff;
}

static void fe_inv(fe o, const fe i)
{
	fe c;
	int a;

	fe_copy(c, i);
	for (a = 253; a >= 0; a--) {
		fe_sq(c, c);
		if (a != 2 && a != 4)
			fe_mul(c, c, i);
	}
	fe_copy(o, c);
}

static void fe_pow2523(fe o, const fe i)
{
	fe c;
	int a;

	fe_copy(c, i);
	for (a = 250; a >= 0; a--) {
		fe_sq(c, c);
		if (a != 1)
			fe_mul(c, c, i);
	}
	fe_copy(o, c);
}

static const fe FE_0 = { 0 };
static const fe FE_1 = { 1 };
static const fe FE_D = {
	0x78a3, 0x1359, 0x4dca, 0x75eb, 0xd8ab, 0x4141, 0x0a4d, 0x0070,
	0xe898, 0x7779, 0x4079, 0x8cc7, 0xfe73, 0x2b6f, 0x6cee, 0x5203
};
static const fe FE_D2 = {
	0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
	0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406
};
static const fe FE_X = {
	0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
	0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169
};
static const fe FE_Y = {
	0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
	0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666
};
static const fe FE_I = {
	0xa0b0, 0x4a0e, 0x1b27, 0xc4ee, 0xe478, 0xad2f, 0x1806, 0x2f43,
	0xd7a7, 0x3dfb, 0x0099, 0x2b4d, 0xdf0b, 0x4fc1, 0x2480, 0x2b83
};

static void ed_add(fe p[4], fe q[4])
{
	fe a, b, c, d, t, e, f, g, h;

	fe_sub(a, p[1], p[0]);
	fe_sub(t, q[1], q[0]);
	fe_mul(a, a, t);
	fe_add(b, p[0], p[1]);
	fe_add(t, q[0], q[1]);
	fe_mul(b, b, t);
	fe_mul(c, p[3], q[3]);
	fe_mul(c, c, FE_D2);
	fe_mul(d, p[2], q[2]);
	fe_add(d, d, d);
	fe_sub(e, b, a);
	fe_sub(f, d, c);
	fe_add(g, d, c);
	fe_add(h, b, a);
	fe_mul(p[0], e, f);
	fe_mul(p[1], h, g);
	fe_mul(p[2], g, f);
	fe_mul(p[3], e, h);
}

static void ed_cswap(fe p[4], fe q[4], unsigned char b)
{
	int i;
	for (i = 0; i < 4; i++)
		fe_sel(p[i], q[i], b);
}

static void ed_pack(unsigned char *r, fe p[4])
{
	fe tx, ty, zi;

	fe_inv(zi, p[2]);
	fe_mul(tx, p[0], zi);
	fe_mul(ty, p[1], zi);
	fe_pack(r, ty);
	r[31] ^= (unsigned char)(fe_par(tx) << 7);
}

static void ed_scalarmult(fe p[4], fe q[4], const unsigned char *s)
{
	int i;

	fe_copy(p[0], FE_0);
	fe_copy(p[1], FE_1);
	fe_copy(p[2], FE_1);
	fe_copy(p[3], FE_0);
	for (i = 255; i >= 0; --i) {
		unsigned char b = (unsigned char)((s[i / 8] >> (i & 7)) & 1);
		ed_cswap(p, q, b);
		ed_add(q, p);
		ed_add(p, p);
		ed_cswap(p, q, b);
	}
}

static void ed_scalarbase(fe p[4], const unsigned char *s)
{
	fe q[4];

	fe_copy(q[0], FE_X);
	fe_copy(q[1], FE_Y);
	fe_copy(q[2], FE_1);
	fe_mul(q[3], FE_X, FE_Y);
	ed_scalarmult(p, q, s);
}

static int ed_unpackneg(fe r[4], const unsigned char *p)
{
	fe t, chk, num, den, den2, den4, den6;

	fe_copy(r[2], FE_1);
	fe_unpack(r[1], p);
	fe_sq(num, r[1]);
	fe_mul(den, num, FE_D);
	fe_sub(num, num, r[2]);
	fe_add(den, r[2], den);
	fe_sq(den2, den);
	fe_sq(den4, den2);
	fe_mul(den6, den4, den2);
	fe_mul(t, den6, num);
	fe_mul(t, t, den);
	fe_pow2523(t, t);
	fe_mul(t, t, num);
	fe_mul(t, t, den);
	fe_mul(t, t, den);
	fe_mul(r[0], t, den);
	fe_sq(chk, r[0]);
	fe_mul(chk, chk, den);
	if (fe_neq(chk, num))
		fe_mul(r[0], r[0], FE_I);
	fe_sq(chk, r[0]);
	fe_mul(chk, chk, den);
	if (fe_neq(chk, num))
		return -1;
	if (fe_par(r[0]) == (p[31] >> 7))
		fe_sub(r[0], FE_0, r[0]);
	fe_mul(r[3], r[0], r[1]);
	return 0;
}

static void ed_modL(unsigned char *r, int64_t x[64])
{
	static const uint64_t L[32] = {
		0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
		0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10
	};
	int64_t carry;
	int i, j;

	for (i = 63; i >= 32; --i) {
		carry = 0;
		for (j = i - 32; j < i - 12; ++j) {
			x[j] += carry - 16 * x[i] * (int64_t)L[j - (i - 32)];
			carry = (x[j] + 128) >> 8;
			x[j] -= carry << 8;
		}
		x[j] += carry;
		x[i] = 0;
	}
	carry = 0;
	for (j = 0; j < 32; j++) {
		x[j] += carry - (x[31] >> 4) * (int64_t)L[j];
		carry = x[j] >> 8;
		x[j] &= 255;
	}
	for (j = 0; j < 32; j++)
		x[j] -= carry * (int64_t)L[j];
	for (i = 0; i < 32; i++) {
		x[i + 1] += x[i] >> 8;
		r[i] = (unsigned char)(x[i] & 255);
	}
}

static void ed_reduce(unsigned char *r)
{
	int64_t x[64];
	int i;

	for (i = 0; i < 64; i++)
		x[i] = (int64_t)r[i];
	for (i = 0; i < 64; i++)
		r[i] = 0;
	ed_modL(r, x);
}

static int ed25519_verify_file(const unsigned char pub[32], const unsigned char sig[64],
			       const char *path)
{
	fe p[4], q[4];
	unsigned char h[64], t[32], chunk[4096], diff = 0;
	sha512_ctx sh;
	int fd, i;
	ssize_t r;

	if (ed_unpackneg(q, pub) != 0)
		return -1;
	sha512_init(&sh);
	sha512_update(&sh, sig, 32);
	sha512_update(&sh, pub, 32);
	fd = open(path, O_RDONLY | O_NOFOLLOW);
	if (fd < 0)
		return -1;
	while ((r = read(fd, chunk, sizeof(chunk))) > 0)
		sha512_update(&sh, chunk, (size_t)r);
	close(fd);
	if (r < 0)
		return -1;
	sha512_final(&sh, h);
	ed_reduce(h);
	ed_scalarmult(p, q, h);
	ed_scalarbase(q, sig + 32);
	ed_add(p, q);
	ed_pack(t, p);
	for (i = 0; i < 32; i++)
		diff |= (unsigned char)(t[i] ^ sig[i]);
	return diff != 0 ? -1 : 0;
}

static int hex_decode(const char *hex, unsigned char *out, size_t n)
{
	size_t i;

	if (!hex || strlen(hex) != n * 2)
		return -1;
	for (i = 0; i < n * 2; i++) {
		char c = hex[i];
		int v;
		if (c >= '0' && c <= '9')
			v = c - '0';
		else if (c >= 'a' && c <= 'f')
			v = c - 'a' + 10;
		else if (c >= 'A' && c <= 'F')
			v = c - 'A' + 10;
		else
			return -1;
		if ((i & 1) == 0)
			out[i / 2] = (unsigned char)(v << 4);
		else
			out[i / 2] |= (unsigned char)v;
	}
	return 0;
}

static void ks_xor(const unsigned char *key, const char *label,
		   const unsigned char *in, unsigned char *out, size_t n)
{
	unsigned char blk[32], cb[4];
	uint32_t ctr = 0;
	size_t off = 0, ll = strlen(label);

	while (off < n) {
		sha256_ctx c;
		unsigned i;
		cb[0] = (unsigned char)(ctr >> 24);
		cb[1] = (unsigned char)(ctr >> 16);
		cb[2] = (unsigned char)(ctr >> 8);
		cb[3] = (unsigned char)ctr;
		sha256_init(&c);
		sha256_update(&c, key, 32);
		sha256_update(&c, label, ll);
		sha256_update(&c, cb, 4);
		sha256_final(&c, blk);
		for (i = 0; i < 32 && off < n; i++, off++)
			out[off] = in[off] ^ blk[i];
		ctr++;
	}
}

static char *sec_api;
static char *sec_host;
static unsigned char hmac_key[32];
static unsigned char sec_pub[32];

static int secrets_init(void)
{
	unsigned char key[32];
	size_t i;

	for (i = 0; i < 32; i++)
		key[i] = SEC_KEY_A[i] ^ SEC_KEY_B[i];
	sec_api = (char *)malloc(SEC_API_LEN + 1);
	sec_host = (char *)malloc(SEC_HOST_LEN + 1);
	if (!sec_api || !sec_host)
		return -1;
	ks_xor(key, "api", SEC_API, (unsigned char *)sec_api, SEC_API_LEN);
	sec_api[SEC_API_LEN] = 0;
	ks_xor(key, "host", SEC_HOST, (unsigned char *)sec_host, SEC_HOST_LEN);
	sec_host[SEC_HOST_LEN] = 0;
	ks_xor(key, "hmac", SEC_HMAC, hmac_key, 32);
	ks_xor(key, "pub", SEC_PUB, sec_pub, 32);
	memset(key, 0, sizeof(key));
	return 0;
}

typedef enum { JV_NULL = 0, JV_BOOL, JV_NUM, JV_STR, JV_ARR, JV_OBJ } jtype;

typedef struct jval jval;
struct jval {
	jtype t;
	int b;
	char *s;
	jval **items;
	char **keys;
	size_t n;
};

typedef struct {
	const char *p;
	size_t len;
	size_t i;
	int depth;
} jparse;

static jval *jparse_val(jparse *p);

static void json_free(jval *v)
{
	size_t k;
	if (!v)
		return;
	if (v->t == JV_STR || v->t == JV_NUM)
		free(v->s);
	if (v->t == JV_ARR || v->t == JV_OBJ) {
		for (k = 0; k < v->n; k++) {
			json_free(v->items[k]);
			if (v->keys)
				free(v->keys[k]);
		}
		free(v->items);
		free(v->keys);
	}
	free(v);
}

static void jskip(jparse *p)
{
	while (p->i < p->len) {
		char c = p->p[p->i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
			p->i++;
		else
			break;
	}
}

static void sb_utf8(sbuf *b, unsigned cp)
{
	if (cp < 0x80) {
		sb_putc(b, (char)cp);
	} else if (cp < 0x800) {
		sb_putc(b, (char)(0xc0 | (cp >> 6)));
		sb_putc(b, (char)(0x80 | (cp & 0x3f)));
	} else if (cp < 0x10000) {
		sb_putc(b, (char)(0xe0 | (cp >> 12)));
		sb_putc(b, (char)(0x80 | ((cp >> 6) & 0x3f)));
		sb_putc(b, (char)(0x80 | (cp & 0x3f)));
	} else {
		sb_putc(b, (char)(0xf0 | (cp >> 18)));
		sb_putc(b, (char)(0x80 | ((cp >> 12) & 0x3f)));
		sb_putc(b, (char)(0x80 | ((cp >> 6) & 0x3f)));
		sb_putc(b, (char)(0x80 | (cp & 0x3f)));
	}
}

static int jhex4(jparse *p, unsigned *out)
{
	unsigned v = 0;
	int k;
	if (p->i + 4 > p->len)
		return -1;
	for (k = 0; k < 4; k++) {
		char c = p->p[p->i++];
		v <<= 4;
		if (c >= '0' && c <= '9')
			v |= (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			v |= (unsigned)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F')
			v |= (unsigned)(c - 'A' + 10);
		else
			return -1;
	}
	*out = v;
	return 0;
}

static char *jstr_parse(jparse *p)
{
	sbuf b;
	if (p->i >= p->len || p->p[p->i] != '"')
		return NULL;
	p->i++;
	sb_init(&b);
	while (p->i < p->len) {
		unsigned char c = (unsigned char)p->p[p->i++];
		if (c == '"') {
			sb_putc(&b, 0);
			b.len--;
			return b.p;
		}
		if (c < 0x20)
			break;
		if (c != '\\') {
			sb_putc(&b, (char)c);
			continue;
		}
		if (p->i >= p->len)
			break;
		{
			char e = p->p[p->i++];
			switch (e) {
			case '"': sb_putc(&b, '"'); break;
			case '\\': sb_putc(&b, '\\'); break;
			case '/': sb_putc(&b, '/'); break;
			case 'b': sb_putc(&b, '\b'); break;
			case 'f': sb_putc(&b, '\f'); break;
			case 'n': sb_putc(&b, '\n'); break;
			case 'r': sb_putc(&b, '\r'); break;
			case 't': sb_putc(&b, '\t'); break;
			case 'u': {
				unsigned cp;
				if (jhex4(p, &cp) != 0) {
					sb_free(&b);
					return NULL;
				}
				if (cp >= 0xd800 && cp <= 0xdbff && p->i + 6 <= p->len &&
				    p->p[p->i] == '\\' && p->p[p->i + 1] == 'u') {
					unsigned lo;
					p->i += 2;
					if (jhex4(p, &lo) != 0) {
						sb_free(&b);
						return NULL;
					}
					if (lo >= 0xdc00 && lo <= 0xdfff)
						cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
					else
						cp = 0xfffd;
				} else if (cp >= 0xd800 && cp <= 0xdfff) {
					cp = 0xfffd;
				}
				sb_utf8(&b, cp);
				break;
			}
			default:
				sb_free(&b);
				return NULL;
			}
		}
	}
	sb_free(&b);
	return NULL;
}

static jval *jnew(jtype t)
{
	jval *v = (jval *)calloc(1, sizeof(*v));
	if (v)
		v->t = t;
	return v;
}

static int jpush(jval *v, char *key, jval *item)
{
	jval **ni = (jval **)realloc(v->items, (v->n + 1) * sizeof(*ni));
	if (!ni)
		return -1;
	v->items = ni;
	if (v->t == JV_OBJ) {
		char **nk = (char **)realloc(v->keys, (v->n + 1) * sizeof(*nk));
		if (!nk)
			return -1;
		v->keys = nk;
		v->keys[v->n] = key;
	}
	v->items[v->n++] = item;
	return 0;
}

static jval *jparse_val(jparse *p)
{
	char c;
	jval *v;

	if (p->depth > 32)
		return NULL;
	jskip(p);
	if (p->i >= p->len)
		return NULL;
	c = p->p[p->i];
	if (c == '{') {
		p->i++;
		p->depth++;
		v = jnew(JV_OBJ);
		if (!v)
			return NULL;
		jskip(p);
		if (p->i < p->len && p->p[p->i] == '}') {
			p->i++;
			p->depth--;
			return v;
		}
		for (;;) {
			char *key;
			jval *item;
			jskip(p);
			key = jstr_parse(p);
			if (!key)
				goto fail;
			jskip(p);
			if (p->i >= p->len || p->p[p->i] != ':') {
				free(key);
				goto fail;
			}
			p->i++;
			item = jparse_val(p);
			if (!item) {
				free(key);
				goto fail;
			}
			if (jpush(v, key, item) != 0) {
				free(key);
				json_free(item);
				goto fail;
			}
			jskip(p);
			if (p->i >= p->len)
				goto fail;
			if (p->p[p->i] == ',') {
				p->i++;
				continue;
			}
			if (p->p[p->i] == '}') {
				p->i++;
				p->depth--;
				return v;
			}
			goto fail;
		}
	} else if (c == '[') {
		p->i++;
		p->depth++;
		v = jnew(JV_ARR);
		if (!v)
			return NULL;
		jskip(p);
		if (p->i < p->len && p->p[p->i] == ']') {
			p->i++;
			p->depth--;
			return v;
		}
		for (;;) {
			jval *item = jparse_val(p);
			if (!item)
				goto fail;
			if (jpush(v, NULL, item) != 0) {
				json_free(item);
				goto fail;
			}
			jskip(p);
			if (p->i >= p->len)
				goto fail;
			if (p->p[p->i] == ',') {
				p->i++;
				continue;
			}
			if (p->p[p->i] == ']') {
				p->i++;
				p->depth--;
				return v;
			}
			goto fail;
		}
	} else if (c == '"') {
		char *s = jstr_parse(p);
		if (!s)
			return NULL;
		v = jnew(JV_STR);
		if (!v) {
			free(s);
			return NULL;
		}
		v->s = s;
		return v;
	} else if (c == 't' && p->i + 4 <= p->len && memcmp(p->p + p->i, "true", 4) == 0) {
		p->i += 4;
		v = jnew(JV_BOOL);
		if (v)
			v->b = 1;
		return v;
	} else if (c == 'f' && p->i + 5 <= p->len && memcmp(p->p + p->i, "false", 5) == 0) {
		p->i += 5;
		return jnew(JV_BOOL);
	} else if (c == 'n' && p->i + 4 <= p->len && memcmp(p->p + p->i, "null", 4) == 0) {
		p->i += 4;
		return jnew(JV_NULL);
	} else if (c == '-' || (c >= '0' && c <= '9')) {
		size_t st = p->i;
		while (p->i < p->len) {
			char d = p->p[p->i];
			if ((d >= '0' && d <= '9') || d == '-' || d == '+' || d == '.' || d == 'e' || d == 'E')
				p->i++;
			else
				break;
		}
		v = jnew(JV_NUM);
		if (!v)
			return NULL;
		v->s = (char *)malloc(p->i - st + 1);
		if (!v->s) {
			free(v);
			return NULL;
		}
		memcpy(v->s, p->p + st, p->i - st);
		v->s[p->i - st] = 0;
		return v;
	}
	return NULL;

fail:
	json_free(v);
	return NULL;
}

static jval *json_parse(const char *text, size_t len)
{
	jparse p;
	jval *root;
	p.p = text;
	p.len = len;
	p.i = 0;
	p.depth = 0;
	root = jparse_val(&p);
	if (!root)
		return NULL;
	jskip(&p);
	if (p.i != p.len) {
		json_free(root);
		return NULL;
	}
	return root;
}

static jval *jget(jval *o, const char *key)
{
	size_t k;
	if (!o || o->t != JV_OBJ)
		return NULL;
	for (k = 0; k < o->n; k++) {
		if (o->keys[k] && strcmp(o->keys[k], key) == 0)
			return o->items[k];
	}
	return NULL;
}

static const char *jstr(jval *v)
{
	return (v && v->t == JV_STR && v->s) ? v->s : NULL;
}

static int jtrue(jval *v)
{
	return v && v->t == JV_BOOL && v->b;
}

static long long jint(jval *v)
{
	if (v && v->t == JV_NUM && v->s)
		return strtoll(v->s, NULL, 10);
	return 0;
}

static void json_write(sbuf *b, jval *v)
{
	size_t k;
	if (!v || v->t == JV_NULL) {
		sb_puts(b, "null");
		return;
	}
	if (v->t == JV_BOOL) {
		sb_puts(b, v->b ? "true" : "false");
		return;
	}
	if (v->t == JV_NUM) {
		sb_puts(b, v->s ? v->s : "0");
		return;
	}
	if (v->t == JV_STR) {
		sb_json_str(b, v->s ? v->s : "");
		return;
	}
	if (v->t == JV_ARR) {
		sb_putc(b, '[');
		for (k = 0; k < v->n; k++) {
			if (k)
				sb_putc(b, ',');
			json_write(b, v->items[k]);
		}
		sb_putc(b, ']');
		return;
	}
	sb_putc(b, '{');
	for (k = 0; k < v->n; k++) {
		if (k)
			sb_putc(b, ',');
		sb_json_str(b, v->keys[k] ? v->keys[k] : "");
		sb_putc(b, ':');
		json_write(b, v->items[k]);
	}
	sb_putc(b, '}');
}

static char *read_file(const char *path, size_t max, int nofollow, size_t *out_len)
{
	int fd = open(path, O_RDONLY | (nofollow ? O_NOFOLLOW : 0));
	char *buf;
	size_t len = 0;
	ssize_t r;

	if (fd < 0)
		return NULL;
	buf = (char *)malloc(max + 1);
	if (!buf) {
		close(fd);
		return NULL;
	}
	while (len < max && (r = read(fd, buf + len, max - len)) > 0)
		len += (size_t)r;
	close(fd);
	buf[len] = 0;
	if (out_len)
		*out_len = len;
	return buf;
}

static char *trim_ws(char *s)
{
	char *e;
	if (!s)
		return s;
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
		s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\n' || e[-1] == '\r'))
		*--e = 0;
	return s;
}

static int write_atomic(const char *path, const void *data, size_t len)
{
	char tmp[256];
	int fd;
	size_t off = 0;
	const char *p = (const char *)data;

	snprintf(tmp, sizeof(tmp), "%s.tmp.%d", path, (int)getpid());
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return -1;
	while (off < len) {
		ssize_t w = write(fd, p + off, len - off);
		if (w <= 0) {
			if (w < 0 && errno == EINTR)
				continue;
			close(fd);
			unlink(tmp);
			return -1;
		}
		off += (size_t)w;
	}
	close(fd);
	if (rename(tmp, path) != 0) {
		unlink(tmp);
		return -1;
	}
	return 0;
}

static int ensure_dir(void)
{
	struct stat st;
	if (lstat(DIR, &st) == 0) {
		if (!S_ISDIR(st.st_mode) || st.st_uid != geteuid())
			return -1;
		chmod(DIR, 0700);
		return 0;
	}
	if (mkdir(DIR, 0700) != 0 && errno != EEXIST)
		return -1;
	if (lstat(DIR, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid())
		return -1;
	chmod(DIR, 0700);
	return 0;
}

static int mac_verify(const unsigned char *data, size_t len, const char *macpath)
{
	char *m = read_file(macpath, 256, 1, NULL);
	char *t;
	unsigned char want[32], got[32], diff = 0;
	int i, ok = 0;

	if (!m)
		return 0;
	t = trim_ws(m);
	if (strlen(t) == 64 && from_hex32(t, want) == 0) {
		hmac_sha256(hmac_key, 32, data, len, got);
		for (i = 0; i < 32; i++)
			diff |= (unsigned char)(got[i] ^ want[i]);
		ok = (diff == 0);
	}
	free(m);
	return ok;
}

static void save_signed(const char *path, const char *macpath, const char *data, size_t len)
{
	char hex[65];
	unsigned char mac[32];

	hmac_sha256(hmac_key, 32, data, len, mac);
	to_hex(mac, 32, hex);
	write_atomic(path, data, len);
	write_atomic(macpath, hex, 64);
}

static char *load_verified(const char *path, const char *macpath, size_t max, size_t *out_len)
{
	size_t len = 0;
	char *buf = read_file(path, max, 1, &len);
	if (!buf)
		return NULL;
	if (!mac_verify((const unsigned char *)buf, len, macpath)) {
		free(buf);
		return NULL;
	}
	if (out_len)
		*out_len = len;
	return buf;
}

static char *get_board(void)
{
	char *s = read_file(PATH_BOARD, 128, 0, NULL);
	if (!s)
		return NULL;
	{
		char *t = trim_ws(s);
		if (t != s)
			memmove(s, t, strlen(t) + 1);
	}
	return s;
}

static char *get_version(void)
{
	char *t = read_file(PATH_OSRELEASE, 2048, 0, NULL);
	const char *p;
	size_t n;
	char *out;

	if (!t)
		return NULL;
	p = strstr(t, "VERSION=\"");
	if (!p) {
		free(t);
		return NULL;
	}
	p += 9;
	n = strcspn(p, "\"");
	out = (char *)malloc(n + 1);
	if (out) {
		memcpy(out, p, n);
		out[n] = 0;
	}
	free(t);
	return out;
}

static int valid_mac(const char *s)
{
	int i;
	if (!s || strlen(s) != 17)
		return 0;
	for (i = 0; i < 17; i++) {
		if ((i % 3) == 2) {
			if (s[i] != ':')
				return 0;
		} else if (!isxdigit((unsigned char)s[i])) {
			return 0;
		}
	}
	return strcasecmp(s, "00:00:00:00:00:00") != 0;
}

static char *get_mac(void)
{
	static const char *devs[] = { "br-lan", "eth0", "eth1", "lan1", NULL };
	int i;
	for (i = 0; devs[i]; i++) {
		char path[256];
		char *s;
		snprintf(path, sizeof(path), PATH_NETDIR "/%s/address", devs[i]);
		s = read_file(path, 64, 0, NULL);
		if (!s)
			continue;
		{
			char *t = trim_ws(s);
			if (t != s)
				memmove(s, t, strlen(t) + 1);
		}
		if (valid_mac(s)) {
			char *q;
			for (q = s; *q; q++)
				*q = (char)tolower((unsigned char)*q);
			return s;
		}
		free(s);
	}
	return NULL;
}

static char *get_hostname(void)
{
	char *s = read_file(PATH_HOSTNAME, 128, 0, NULL);
	if (!s)
		return NULL;
	{
		char *t = trim_ws(s);
		if (t != s)
			memmove(s, t, strlen(t) + 1);
	}
	return s;
}

static void urlenc(sbuf *b, const char *s)
{
	const unsigned char *p = (const unsigned char *)(s ? s : "");
	for (; *p; p++) {
		unsigned char c = *p;
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			sb_putc(b, (char)c);
		else
			sb_printf(b, "%%%02X", c);
	}
}

static int fw_url_ok(const char *url)
{
	const char *h, *path;
	size_t hl, i, expect;

	if (!url || strncmp(url, "https://", 8) != 0)
		return 0;
	h = url + 8;
	hl = strcspn(h, "/?#");
	expect = strlen(sec_host);
	if (hl != expect || expect == 0)
		return 0;
	for (i = 0; i < hl; i++) {
		if (tolower((unsigned char)h[i]) != tolower((unsigned char)sec_host[i]))
			return 0;
	}
	path = h + hl;
	if (strncmp(path, FW_PATH_PREFIX, strlen(FW_PATH_PREFIX)) != 0)
		return 0;
	if (strstr(path, "..") != NULL)
		return 0;
	return 1;
}

static int run_argv(char *const argv[], const char *logpath, char **out, size_t *outlen)
{
	int pfd[2] = { -1, -1 };
	pid_t pid;
	int status = 0;
	int want_out = (out != NULL);

	if (want_out && pipe(pfd) != 0)
		return -1;
	pid = fork();
	if (pid < 0) {
		if (want_out) {
			close(pfd[0]);
			close(pfd[1]);
		}
		return -1;
	}
	if (pid == 0) {
		int dn = open("/dev/null", O_RDWR);
		if (want_out) {
			close(pfd[0]);
			dup2(pfd[1], 1);
			close(pfd[1]);
			if (dn >= 0) {
				dup2(dn, 2);
				close(dn);
			}
		} else if (logpath) {
			int fd = open(logpath, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
			if (fd >= 0) {
				dup2(fd, 1);
				dup2(fd, 2);
				close(fd);
			}
			if (dn >= 0) {
				dup2(dn, 0);
				close(dn);
			}
		} else if (dn >= 0) {
			dup2(dn, 0);
			dup2(dn, 1);
			dup2(dn, 2);
			close(dn);
		}
		execv(argv[0], argv);
		_exit(127);
	}
	if (want_out) {
		size_t cap = 1024, len = 0;
		char *buf;
		ssize_t r;
		close(pfd[1]);
		buf = (char *)malloc(cap);
		if (buf) {
			while (len + 1 < cap && (r = read(pfd[0], buf + len, cap - 1 - len)) > 0) {
				len += (size_t)r;
				if (len + 1 >= cap && cap < 65536) {
					size_t nc = cap * 2;
					char *nb = (char *)realloc(buf, nc);
					if (nb) {
						buf = nb;
						cap = nc;
					} else {
						break;
					}
				}
			}
			buf[len] = 0;
			*out = buf;
			if (outlen)
				*outlen = len;
		} else {
			*out = NULL;
			if (outlen)
				*outlen = 0;
			while (read(pfd[0], &r, 1) > 0)
				;
		}
		close(pfd[0]);
	}
	if (waitpid(pid, &status, 0) < 0)
		return -1;
	if (WIFEXITED(status))
		return WEXITSTATUS(status);
	return 128 + (WIFSIGNALED(status) ? WTERMSIG(status) : 0);
}

static int fetch_url(const char *url, const char *outpath, int timeout)
{
	char tbuf[16];
	char *argv[8];
	snprintf(tbuf, sizeof(tbuf), "%d", timeout);
	argv[0] = (char *)CMD_FETCH;
	argv[1] = (char *)"-q";
	argv[2] = (char *)"-T";
	argv[3] = tbuf;
	argv[4] = (char *)"-O";
	argv[5] = (char *)outpath;
	argv[6] = (char *)url;
	argv[7] = NULL;
	return run_argv(argv, NULL, NULL, NULL);
}

static int sha256_file(const char *path, char hex[65])
{
	int fd = open(path, O_RDONLY | O_NOFOLLOW);
	sha256_ctx c;
	unsigned char buf[4096], d[32];
	ssize_t r;

	if (fd < 0)
		return -1;
	sha256_init(&c);
	while ((r = read(fd, buf, sizeof(buf))) > 0)
		sha256_update(&c, buf, (size_t)r);
	close(fd);
	if (r < 0)
		return -1;
	sha256_final(&c, d);
	to_hex(d, 32, hex);
	return 0;
}

static int sysupgrade_check(const char *fw)
{
	char *argv[4];
	argv[0] = (char *)CMD_SYSUPGRADE;
	argv[1] = (char *)"-T";
	argv[2] = (char *)fw;
	argv[3] = NULL;
	return run_argv(argv, NULL, NULL, NULL);
}

static void print_sb(sbuf *b)
{
	fputs(b->p ? b->p : "", stdout);
	fputc('\n', stdout);
	fflush(stdout);
}

static void emit_check_error(const char *err, const char *msg)
{
	sbuf b;
	sb_init(&b);
	sb_puts(&b, "{\"ok\":false,\"update\":false,\"error\":");
	sb_json_str(&b, err);
	sb_puts(&b, ",\"message\":");
	sb_json_str(&b, msg);
	sb_putc(&b, '}');
	print_sb(&b);
	sb_free(&b);
}

static void save_status(sbuf *b)
{
	if (ensure_dir() != 0)
		return;
	save_signed(F_STATE, F_STATE_MAC, b->p ? b->p : "{}", b->p ? b->len : 2);
}

static sbuf st_begin(const char *phase)
{
	sbuf b;
	sb_init(&b);
	sb_puts(&b, "{\"phase\":");
	sb_json_str(&b, phase);
	return b;
}

static void st_s(sbuf *b, const char *k, const char *v)
{
	add_kv_str(b, k, v);
}

static void st_i(sbuf *b, const char *k, long long v)
{
	add_kv_int(b, k, v);
}

static void st_b(sbuf *b, const char *k, int v)
{
	add_kv_bool(b, k, v);
}

static void st_save(sbuf *b)
{
	sb_putc(b, '}');
	save_status(b);
	sb_free(b);
}

static void st_emit(sbuf *b)
{
	sb_putc(b, '}');
	save_status(b);
	print_sb(b);
	sb_free(b);
}

static void cmd_check(void)
{
	char *board, *ver, *mac, *hn;
	sbuf url, out;
	jval *root = NULL;
	char *raw = NULL;
	size_t rawlen = 0;

	ensure_dir();
	board = get_board();
	ver = get_version();
	mac = get_mac();
	hn = get_hostname();
	if (!board || !*board) {
		emit_check_error("no_board", "无法识别设备型号");
		goto done;
	}
	if (!ver || !*ver) {
		emit_check_error("no_version", "无法读取当前固件版本");
		goto done;
	}
	if (!mac || !*mac) {
		emit_check_error("no_mac", "无法读取设备 MAC 地址");
		goto done;
	}

	sb_init(&url);
	sb_puts(&url, sec_api);
	sb_puts(&url, "?board=");
	urlenc(&url, board);
	sb_puts(&url, "&version=");
	urlenc(&url, ver);
	sb_puts(&url, "&mac=");
	urlenc(&url, mac);
	sb_puts(&url, "&hostname=");
	urlenc(&url, hn ? hn : "");

	unlink(F_CHECK);
	unlink(F_CHECK_MAC);
	fetch_url(url.p ? url.p : "", F_CHECK, 15);
	raw = read_file(F_CHECK, 65536, 1, &rawlen);
	if (!raw) {
		unlink(F_CHECK);
		unlink(F_CHECK_MAC);
		emit_check_error("network", "无法连接更新服务器，请检查网络后重试");
		sb_free(&url);
		goto done;
	}
	root = json_parse(raw, rawlen);
	if (!root || root->t != JV_OBJ) {
		json_free(root);
		root = NULL;
		unlink(F_CHECK);
		unlink(F_CHECK_MAC);
		emit_check_error("network", "无法连接更新服务器，请检查网络后重试");
		sb_free(&url);
		goto done;
	}
	if (jtrue(jget(root, "ok")) && jtrue(jget(root, "update"))) {
		const char *u = jstr(jget(root, "url"));
		if (!u || !fw_url_ok(u)) {
			json_free(root);
			root = NULL;
			unlink(F_CHECK);
			unlink(F_CHECK_MAC);
			emit_check_error("bad_url", "更新地址校验失败，已拒绝");
			sb_free(&url);
			goto done;
		}
	}
	sb_init(&out);
	json_write(&out, root);
	if (jtrue(jget(root, "ok"))) {
		save_signed(F_CHECK, F_CHECK_MAC, out.p ? out.p : "{}", out.len);
	} else {
		unlink(F_CHECK);
		unlink(F_CHECK_MAC);
	}
	print_sb(&out);
	sb_free(&out);
	json_free(root);
	sb_free(&url);
	raw = NULL;

done:
	free(board);
	free(ver);
	free(mac);
	free(hn);
	free(raw);
}

static void cmd_download(void)
{
	char *craw = NULL;
	jval *chk = NULL;
	const char *url, *expect, *expect_md5, *sighex, *ver;
	long long size, got = 0;
	sbuf b;
	char hex[65], md5hex[33];
	unsigned char sig[64];
	int rc;

	ensure_dir();
	craw = load_verified(F_CHECK, F_CHECK_MAC, 65536, NULL);
	if (craw)
		chk = json_parse(craw, strlen(craw));
	{
		url = NULL;
		expect = NULL;
		ver = (chk && jstr(jget(chk, "version"))) ? jstr(jget(chk, "version")) : "";
		size = chk ? jint(jget(chk, "size")) : 0;
		if (!chk || !jtrue(jget(chk, "update")) || !(url = jstr(jget(chk, "url")))) {
			b = st_begin("error");
			st_s(&b, "error", "no_update");
			st_s(&b, "message", "尚未检测到可用更新，请先检测更新");
			st_emit(&b);
			goto done;
		}
		expect = jstr(jget(chk, "sha256"));
		expect_md5 = jstr(jget(chk, "md5"));
		sighex = jstr(jget(chk, "sig"));
		if (!fw_url_ok(url)) {
			b = st_begin("error");
			st_s(&b, "error", "bad_url");
			st_s(&b, "version", ver);
			st_i(&b, "size", size);
			st_s(&b, "message", "更新地址校验失败，请重新检测更新");
			st_emit(&b);
			goto done;
		}
	}

	unlink(F_FW);
	b = st_begin("downloading");
	st_s(&b, "version", ver);
	st_i(&b, "size", size);
	st_i(&b, "got", 0);
	st_s(&b, "message", "正在下载固件…");
	st_i(&b, "ts", (long long)time(NULL));
	st_save(&b);

	rc = fetch_url(url, F_FW, 120);
	{
		struct stat st;
		if (lstat(F_FW, &st) == 0 && S_ISREG(st.st_mode))
			got = (long long)st.st_size;
		else
			got = 0;
	}
	if (rc != 0 || got <= 0 || (size > 0 && got != size)) {
		char msg[160];
		unlink(F_FW);
		snprintf(msg, sizeof(msg), "固件下载失败（已下载 %lld / %lld 字节）", got, size);
		b = st_begin("error");
		st_s(&b, "error", "download_failed");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", msg);
		st_emit(&b);
		goto done;
	}

	b = st_begin("verifying");
	st_s(&b, "version", ver);
	st_i(&b, "size", size);
	st_i(&b, "got", got);
	st_s(&b, "message", "正在校验固件（MD5 / SHA256 / 签名）…");
	st_save(&b);

	md5hex[0] = 0;
	if (md5_file_hex(F_FW, md5hex) != 0 || !expect_md5 || !*expect_md5 ||
	    strcasecmp(md5hex, expect_md5) != 0) {
		unlink(F_FW);
		b = st_begin("error");
		st_s(&b, "error", "md5_mismatch");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", "固件 MD5 校验失败（文件损坏或被篡改）");
		st_emit(&b);
		goto done;
	}

	hex[0] = 0;
	if (sha256_file(F_FW, hex) != 0 || !expect || !*expect || strcasecmp(hex, expect) != 0) {
		unlink(F_FW);
		b = st_begin("error");
		st_s(&b, "error", "sha256_mismatch");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", "固件 SHA256 校验失败（文件损坏或被篡改）");
		st_emit(&b);
		goto done;
	}

	if (!sighex || hex_decode(sighex, sig, 64) != 0) {
		unlink(F_FW);
		b = st_begin("error");
		st_s(&b, "error", "sig_missing");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", "更新信息缺少固件签名，已拒绝升级");
		st_emit(&b);
		goto done;
	}
	if (ed25519_verify_file(sec_pub, sig, F_FW) != 0) {
		unlink(F_FW);
		b = st_begin("error");
		st_s(&b, "error", "sig_mismatch");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", "固件签名校验失败（来源不可信或已被篡改）");
		st_emit(&b);
		goto done;
	}

	if (sysupgrade_check(F_FW) != 0) {
		unlink(F_FW);
		b = st_begin("error");
		st_s(&b, "error", "verify_failed");
		st_s(&b, "version", ver);
		st_i(&b, "size", size);
		st_s(&b, "message", "镜像校验失败（机型不匹配或文件损坏），已拒绝升级");
		st_emit(&b);
		goto done;
	}

	b = st_begin("ready");
	st_b(&b, "verified", 1);
	st_s(&b, "version", ver);
	st_i(&b, "size", size);
	st_i(&b, "got", got);
	st_s(&b, "sha256", hex);
	st_s(&b, "md5", md5hex);
	st_s(&b, "sig", sighex);
	st_s(&b, "message", "下载并校验完成（MD5 / SHA256 / 签名），准备升级");
	st_emit(&b);

done:
	json_free(chk);
	free(craw);
}

static void cmd_flash(const char *mode)
{
	int keep = (mode && strcmp(mode, "keep") == 0);
	char *sraw = NULL;
	jval *st = NULL;
	sbuf b;
	char hex[65], md5hex[33];
	unsigned char sig[64];
	const char *sver = "", *ssha = "", *smd5 = "", *ssig = "";
	struct stat fst;

	ensure_dir();
	sraw = load_verified(F_STATE, F_STATE_MAC, 65536, NULL);
	if (sraw)
		st = json_parse(sraw, strlen(sraw));
	if (!st || !jtrue(jget(st, "verified")) || !jstr(jget(st, "phase")) ||
	    strcmp(jstr(jget(st, "phase")), "ready") != 0) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"not_ready\",\"message\":");
		sb_json_str(&b, "固件尚未下载或校验未通过，不能升级");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	sver = jstr(jget(st, "version")) ? jstr(jget(st, "version")) : "";
	ssha = jstr(jget(st, "sha256")) ? jstr(jget(st, "sha256")) : "";
	smd5 = jstr(jget(st, "md5")) ? jstr(jget(st, "md5")) : "";
	ssig = jstr(jget(st, "sig")) ? jstr(jget(st, "sig")) : "";
	if (lstat(F_FW, &fst) != 0 || !S_ISREG(fst.st_mode)) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"no_file\",\"message\":");
		sb_json_str(&b, "固件文件不存在，请重新下载");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	hex[0] = 0;
	if (sha256_file(F_FW, hex) != 0 || (*ssha && strcasecmp(hex, ssha) != 0)) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"changed\",\"message\":");
		sb_json_str(&b, "固件文件校验不一致，请重新下载");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	md5hex[0] = 0;
	if (md5_file_hex(F_FW, md5hex) != 0 || !*smd5 || strcasecmp(md5hex, smd5) != 0) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"md5_mismatch\",\"message\":");
		sb_json_str(&b, "固件 MD5 校验不一致，请重新下载");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	if (!*ssig || hex_decode(ssig, sig, 64) != 0) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"sig_missing\",\"message\":");
		sb_json_str(&b, "固件签名缺失，请重新下载");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	if (ed25519_verify_file(sec_pub, sig, F_FW) != 0) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"sig_mismatch\",\"message\":");
		sb_json_str(&b, "固件签名校验不一致（来源不可信或已被篡改），已拒绝升级");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}
	if (sysupgrade_check(F_FW) != 0) {
		sb_init(&b);
		sb_puts(&b, "{\"ok\":false,\"error\":\"verify_failed\",\"message\":");
		sb_json_str(&b, "镜像校验失败，已拒绝升级");
		sb_putc(&b, '}');
		print_sb(&b);
		sb_free(&b);
		goto done;
	}

	b = st_begin("flashing");
	st_b(&b, "keep", keep);
	st_b(&b, "verified", 1);
	st_s(&b, "version", sver);
	st_s(&b, "sha256", hex);
	st_s(&b, "message", "正在刷写固件并重启…");
	sb_putc(&b, '}');
	save_status(&b);
	sb_free(&b);

	sync();
	{
		char *argv[4];
		int rc;
		argv[0] = (char *)CMD_SYSUPGRADE;
		argv[1] = keep ? (char *)F_FW : (char *)"-n";
		argv[2] = keep ? NULL : (char *)F_FW;
		argv[3] = NULL;
		rc = run_argv(argv, F_FLASH_LOG, NULL, NULL);
		if (rc != 0) {
			char msg[160];
			snprintf(msg, sizeof(msg), "刷写失败（sysupgrade 返回 %d），设备仍运行原系统", rc);
			b = st_begin("error");
			st_s(&b, "error", "flash_failed");
			st_s(&b, "version", sver);
			st_s(&b, "message", msg);
			st_emit(&b);
			goto done;
		}
	}

	sb_init(&b);
	sb_puts(&b, "{\"ok\":true,\"phase\":\"flashing\"");
	st_b(&b, "keep", keep);
	st_s(&b, "message", "正在刷写固件并重启，约 1-2 分钟后自动重启");
	sb_putc(&b, '}');
	print_sb(&b);
	sb_free(&b);

done:
	json_free(st);
	free(sraw);
}

static void cmd_status(void)
{
	char *board = get_board();
	char *ver = get_version();
	char *mac = get_mac();
	char *sraw = NULL, *craw = NULL, *sraw2 = NULL, *craw2 = NULL;
	jval *st = NULL, *chk = NULL;
	const char *phase = "idle", *message = "", *error = "", *sver = "", *ssha = "";
	int verified = 0, keep = 0;
	long long size = 0, got = 0;
	struct stat fst;
	sbuf b;

	sraw = load_verified(F_STATE, F_STATE_MAC, 65536, NULL);
	if (sraw) {
		sraw2 = sraw;
		st = json_parse(sraw2, strlen(sraw2));
	}
	craw = load_verified(F_CHECK, F_CHECK_MAC, 65536, NULL);
	if (craw) {
		craw2 = craw;
		chk = json_parse(craw2, strlen(craw2));
		if (chk && chk->t != JV_OBJ) {
			json_free(chk);
			chk = NULL;
		}
	}
	if (st && st->t == JV_OBJ) {
		if (jstr(jget(st, "phase")))
			phase = jstr(jget(st, "phase"));
		if (jstr(jget(st, "message")))
			message = jstr(jget(st, "message"));
		if (jstr(jget(st, "error")))
			error = jstr(jget(st, "error"));
		if (jstr(jget(st, "version")))
			sver = jstr(jget(st, "version"));
		if (jstr(jget(st, "sha256")))
			ssha = jstr(jget(st, "sha256"));
		verified = jtrue(jget(st, "verified"));
		keep = jtrue(jget(st, "keep"));
		size = jint(jget(st, "size"));
	}
	if (lstat(F_FW, &fst) == 0 && S_ISREG(fst.st_mode))
		got = (long long)fst.st_size;

	sb_init(&b);
	sb_puts(&b, "{\"ok\":true");
	add_kv_str(&b, "board", board ? board : "");
	add_kv_str(&b, "current", ver ? ver : "");
	add_kv_str(&b, "mac", mac ? mac : "");
	add_kv_str(&b, "phase", phase);
	add_kv_str(&b, "message", message);
	add_kv_str(&b, "error", error);
	add_kv_bool(&b, "verified", verified);
	add_kv_bool(&b, "keep", keep);
	add_kv_str(&b, "version", sver);
	add_kv_int(&b, "size", size);
	add_kv_int(&b, "got", got);
	add_kv_str(&b, "sha256", ssha);
	sb_puts(&b, ",\"check\":");
	if (chk)
		json_write(&b, chk);
	else
		sb_puts(&b, "null");
	sb_putc(&b, '}');
	print_sb(&b);
	sb_free(&b);

	json_free(st);
	json_free(chk);
	free(sraw2);
	free(craw2);
	free(board);
	free(ver);
	free(mac);
}

static void emit_usage(void)
{
	sbuf b;
	sb_init(&b);
	sb_puts(&b, "{\"ok\":false,\"error\":\"usage\",\"message\":");
	sb_json_str(&b, "用法: ywrt-ota check|download|status|flash [keep|clean]");
	sb_putc(&b, '}');
	print_sb(&b);
	sb_free(&b);
}

int main(int argc, char **argv)
{
	const char *cmd;

	umask(077);
	if (secrets_init() != 0) {
		fputs("{\"ok\":false,\"error\":\"internal\",\"message\":\"内部错误\"}\n", stdout);
		return 1;
	}
	cmd = (argc > 1) ? argv[1] : "";
	if (strcmp(cmd, "check") == 0)
		cmd_check();
	else if (strcmp(cmd, "download") == 0)
		cmd_download();
	else if (strcmp(cmd, "status") == 0)
		cmd_status();
	else if (strcmp(cmd, "flash") == 0)
		cmd_flash((argc > 2) ? argv[2] : "clean");
	else {
		emit_usage();
		return 2;
	}
	return 0;
}
