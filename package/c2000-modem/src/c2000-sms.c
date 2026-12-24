
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <unistd.h>
#include <fcntl.h>
#include <termios.h>
#include <errno.h>
#include <time.h>
#include <sys/select.h>

struct sbuf {
	char *p;
	size_t len, cap;
};

static void sb_init(struct sbuf *b)
{
	b->cap = 256;
	b->len = 0;
	b->p = (char *)malloc(b->cap);
	if (b->p)
		b->p[0] = 0;
}

static void sb_free(struct sbuf *b)
{
	free(b->p);
	b->p = NULL;
	b->len = b->cap = 0;
}

static void sb_reserve(struct sbuf *b, size_t extra)
{
	size_t nc;
	char *np;

	if (!b->p)
		return;
	if (b->len + extra + 1 <= b->cap)
		return;
	nc = b->cap;
	while (nc < b->len + extra + 1)
		nc *= 2;
	np = (char *)realloc(b->p, nc);
	if (!np)
		return;
	b->p = np;
	b->cap = nc;
}

static void sb_addn(struct sbuf *b, const char *s, size_t n)
{
	sb_reserve(b, n);
	if (!b->p)
		return;
	memcpy(b->p + b->len, s, n);
	b->len += n;
	b->p[b->len] = 0;
}

static void sb_adds(struct sbuf *b, const char *s)
{
	sb_addn(b, s, strlen(s));
}

static void sb_addc(struct sbuf *b, char c)
{
	sb_addn(b, &c, 1);
}

static void sb_addf(struct sbuf *b, const char *fmt, ...)
{
	char tmp[512];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(tmp, sizeof(tmp), fmt, ap);
	va_end(ap);
	sb_adds(b, tmp);
}

static void sb_json_str(struct sbuf *b, const char *s)
{
	sb_addc(b, '"');
	for (; s && *s; s++) {
		unsigned char c = (unsigned char)*s;
		switch (c) {
		case '"': sb_adds(b, "\\\""); break;
		case '\\': sb_adds(b, "\\\\"); break;
		case '\n': sb_adds(b, "\\n"); break;
		case '\r': sb_adds(b, "\\r"); break;
		case '\t': sb_adds(b, "\\t"); break;
		default:
			if (c < 0x20)
				sb_addf(b, "\\u%04x", c);
			else
				sb_addc(b, (char)c);
		}
	}
	sb_addc(b, '"');
}

static unsigned utf8_decode(const unsigned char *s, size_t len, size_t *used)
{
	unsigned c = s[0];

	if (c < 0x80) {
		*used = 1;
		return c;
	}
	if ((c & 0xE0) == 0xC0 && len >= 2 && (s[1] & 0xC0) == 0x80) {
		*used = 2;
		return ((c & 0x1F) << 6) | (s[1] & 0x3F);
	}
	if ((c & 0xF0) == 0xE0 && len >= 3 && (s[1] & 0xC0) == 0x80 &&
	    (s[2] & 0xC0) == 0x80) {
		*used = 3;
		return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
	}
	if ((c & 0xF8) == 0xF0 && len >= 4 && (s[1] & 0xC0) == 0x80 &&
	    (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
		*used = 4;
		return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) |
		       ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
	}
	*used = 1;
	return 0xFFFD;
}

static void utf8_encode(struct sbuf *b, unsigned cp)
{
	if (cp < 0x80) {
		sb_addc(b, (char)cp);
	} else if (cp < 0x800) {
		sb_addc(b, (char)(0xC0 | (cp >> 6)));
		sb_addc(b, (char)(0x80 | (cp & 0x3F)));
	} else if (cp < 0x10000) {
		sb_addc(b, (char)(0xE0 | (cp >> 12)));
		sb_addc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sb_addc(b, (char)(0x80 | (cp & 0x3F)));
	} else {
		sb_addc(b, (char)(0xF0 | (cp >> 18)));
		sb_addc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
		sb_addc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
		sb_addc(b, (char)(0x80 | (cp & 0x3F)));
	}
}

static void utf8_put(char *out, size_t outsz, size_t *n, unsigned cp)
{
	char tmp[4];
	int l = 0, i;

	if (cp < 0x80) {
		tmp[l++] = (char)cp;
	} else if (cp < 0x800) {
		tmp[l++] = (char)(0xC0 | (cp >> 6));
		tmp[l++] = (char)(0x80 | (cp & 0x3F));
	} else if (cp < 0x10000) {
		tmp[l++] = (char)(0xE0 | (cp >> 12));
		tmp[l++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		tmp[l++] = (char)(0x80 | (cp & 0x3F));
	} else {
		tmp[l++] = (char)(0xF0 | (cp >> 18));
		tmp[l++] = (char)(0x80 | ((cp >> 12) & 0x3F));
		tmp[l++] = (char)(0x80 | ((cp >> 6) & 0x3F));
		tmp[l++] = (char)(0x80 | (cp & 0x3F));
	}
	for (i = 0; i < l; i++)
		if (*n + 1 < outsz)
			out[(*n)++] = tmp[i];
}

static const uint16_t gsm7_basic[128] = {
	0x0040, 0x00A3, 0x0024, 0x00A5, 0x00E8, 0x00E9, 0x00F9, 0x00EC,
	0x00F2, 0x00C7, 0x000A, 0x00D8, 0x00F8, 0x000D, 0x00C5, 0x00E5,
	0x0394, 0x005F, 0x03A6, 0x0393, 0x039B, 0x03A9, 0x03A0, 0x03A8,
	0x03A3, 0x0398, 0x039E, 0x001B, 0x00C6, 0x00E6, 0x00DF, 0x00C9,
	0x0020, 0x0021, 0x0022, 0x0023, 0x00A4, 0x0025, 0x0026, 0x0027,
	0x0028, 0x0029, 0x002A, 0x002B, 0x002C, 0x002D, 0x002E, 0x002F,
	0x0030, 0x0031, 0x0032, 0x0033, 0x0034, 0x0035, 0x0036, 0x0037,
	0x0038, 0x0039, 0x003A, 0x003B, 0x003C, 0x003D, 0x003E, 0x003F,
	0x00A1, 0x0041, 0x0042, 0x0043, 0x0044, 0x0045, 0x0046, 0x0047,
	0x0048, 0x0049, 0x004A, 0x004B, 0x004C, 0x004D, 0x004E, 0x004F,
	0x0050, 0x0051, 0x0052, 0x0053, 0x0054, 0x0055, 0x0056, 0x0057,
	0x0058, 0x0059, 0x005A, 0x00C4, 0x00D6, 0x00D1, 0x00DC, 0x00A7,
	0x00BF, 0x0061, 0x0062, 0x0063, 0x0064, 0x0065, 0x0066, 0x0067,
	0x0068, 0x0069, 0x006A, 0x006B, 0x006C, 0x006D, 0x006E, 0x006F,
	0x0070, 0x0071, 0x0072, 0x0073, 0x0074, 0x0075, 0x0076, 0x0077,
	0x0078, 0x0079, 0x007A, 0x00E4, 0x00F6, 0x00F1, 0x00FC, 0x00E0
};

static unsigned gsm7_ext_cp(int v)
{
	switch (v) {
	case 0x0A: return 0x000C;
	case 0x14: return '^';
	case 0x28: return '{';
	case 0x29: return '}';
	case 0x2F: return '\\';
	case 0x3C: return '[';
	case 0x3D: return '~';
	case 0x3E: return ']';
	case 0x40: return '|';
	case 0x65: return 0x20AC;
	}
	return 0;
}

static int gsm7_encode_cp(unsigned cp, int *ext)
{
	int i;

	*ext = 0;
	if (cp == 0x1B)
		return -1;
	for (i = 0; i < 128; i++)
		if (i != 0x1B && gsm7_basic[i] == cp)
			return i;
	switch (cp) {
	case 0x000C: *ext = 1; return 0x0A;
	case '^': *ext = 1; return 0x14;
	case '{': *ext = 1; return 0x28;
	case '}': *ext = 1; return 0x29;
	case '\\': *ext = 1; return 0x2F;
	case '[': *ext = 1; return 0x3C;
	case '~': *ext = 1; return 0x3D;
	case ']': *ext = 1; return 0x3E;
	case '|': *ext = 1; return 0x40;
	case 0x20AC: *ext = 1; return 0x65;
	}
	return -1;
}

static int gsm7_pack(const uint8_t *septets, int n, uint8_t *out)
{
	int i;
	int bytes = (n * 7 + 7) / 8;

	memset(out, 0, bytes);
	for (i = 0; i < n; i++) {
		int bit = i * 7;
		int idx = bit / 8;
		int off = bit % 8;
		unsigned v = septets[i] & 0x7F;

		out[idx] |= (uint8_t)(v << off);
		if (off > 1)
			out[idx + 1] |= (uint8_t)(v >> (8 - off));
	}
	return bytes;
}

static int gsm7_unpack(const uint8_t *in, int in_bytes, int bit_offset,
		       int septets, uint8_t *out)
{
	int i;

	for (i = 0; i < septets; i++) {
		int bit = bit_offset + i * 7;
		int idx = bit / 8;
		int off = bit % 8;
		unsigned v;

		if (idx >= in_bytes)
			return i;
		v = (unsigned)in[idx] >> off;
		if (off > 1 && idx + 1 < in_bytes)
			v |= (unsigned)in[idx + 1] << (8 - off);
		out[i] = (uint8_t)(v & 0x7F);
	}
	return septets;
}

static int hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int is_hex_line(const char *s)
{
	int n = 0;

	if (!s || !*s)
		return 0;
	for (; *s; s++) {
		if (hexval((unsigned char)*s) < 0)
			return 0;
		n++;
	}
	return n >= 2 && (n % 2) == 0;
}

static int hex2bytes(const char *hex, uint8_t *out, int max)
{
	int n = 0;

	while (*hex) {
		int hi, lo;

		if (*hex == ' ' || *hex == '\t' || *hex == '\r' || *hex == '\n') {
			hex++;
			continue;
		}
		hi = hexval((unsigned char)hex[0]);
		if (hi < 0)
			return -1;
		lo = hexval((unsigned char)hex[1]);
		if (lo < 0)
			return -1;
		if (n >= max)
			return -1;
		out[n++] = (uint8_t)((hi << 4) | lo);
		hex += 2;
	}
	return n;
}

static void bytes2hex(struct sbuf *b, const uint8_t *p, int n)
{
	static const char H[] = "0123456789ABCDEF";
	int i;

	for (i = 0; i < n; i++) {
		sb_addc(b, H[p[i] >> 4]);
		sb_addc(b, H[p[i] & 0x0F]);
	}
}

enum { ENC_GSM7 = 0, ENC_8BIT = 1, ENC_UCS2 = 2 };

struct sms_dec {
	char sender[64];
	char scts[32];
	char alpha[128];
	int stat;
	int dcs;
	int encoding;
	struct sbuf text;
	int has_concat;
	int concat_ref, concat_total, concat_seq;
	char err[128];
};

static int dcs_encoding(int dcs)
{
	if ((dcs & 0xF0) == 0xF0) {
		int b = dcs & 0x0C;
		if (b == 4) return ENC_8BIT;
		if (b == 8) return ENC_UCS2;
		return ENC_GSM7;
	}
	if ((dcs & 0xC0) == 0x00) {
		int b = dcs & 0x0C;
		if (b == 4) return ENC_8BIT;
		if (b == 8) return ENC_UCS2;
		return ENC_GSM7;
	}
	if ((dcs & 0xF0) == 0xE0)
		return ENC_UCS2;
	return ENC_GSM7;
}

static void decode_addr(const uint8_t *p, int len, int toa, char *out, size_t outsz)
{
	size_t n = 0;
	int i;

	if ((toa & 0x70) == 0x50) {
		int bytes = (len + 1) / 2;
		int septets = (len * 4) / 7;
		uint8_t sept[128];
		int k;

		if (septets > (int)sizeof(sept))
			septets = (int)sizeof(sept);
		k = gsm7_unpack(p, bytes, 0, septets, sept);
		for (i = 0; i < k; i++) {
			unsigned cp;

			if (sept[i] == 0x1B && i + 1 < k) {
				cp = gsm7_ext_cp(sept[++i]);
				if (!cp) cp = '?';
			} else {
				cp = gsm7_basic[sept[i] & 0x7F];
			}
			utf8_put(out, outsz, &n, cp);
		}
		out[n] = 0;
		return;
	}
	if ((toa & 0x70) == 0x10 && n + 1 < outsz)
		out[n++] = '+';
	for (i = 0; i < len; i++) {
		int byte = p[i / 2];
		int nib = (i % 2 == 0) ? (byte & 0x0F) : ((byte >> 4) & 0x0F);

		if (nib == 0x0F)
			break;
		if (nib > 9)
			nib = 0;
		if (n + 1 < outsz)
			out[n++] = (char)('0' + nib);
	}
	out[n] = 0;
}

static void decode_scts(const uint8_t *p, char *out, size_t sz)
{
	int yy = (p[0] & 15) * 10 + ((p[0] >> 4) & 15);
	int mo = (p[1] & 15) * 10 + ((p[1] >> 4) & 15);
	int dd = (p[2] & 15) * 10 + ((p[2] >> 4) & 15);
	int hh = (p[3] & 15) * 10 + ((p[3] >> 4) & 15);
	int mi = (p[4] & 15) * 10 + ((p[4] >> 4) & 15);
	int ss = (p[5] & 15) * 10 + ((p[5] >> 4) & 15);
	int tz_lo = p[6] & 15;
	int tz_hi = (p[6] >> 4) & 15;
	int sign = (tz_hi & 8) ? -1 : 1;
	int q = tz_lo * 10 + (tz_hi & 7);
	int mins = q * 15;

	snprintf(out, sz, "20%02d-%02d-%02d %02d:%02d:%02d%s%02d:%02d",
		 yy, mo, dd, hh, mi, ss, sign < 0 ? "-" : "+",
		 mins / 60, mins % 60);
}

static void utf16be_to_utf8(const uint8_t *p, int nbytes, struct sbuf *out)
{
	int i;

	for (i = 0; i + 1 < nbytes; i += 2) {
		unsigned u = ((unsigned)p[i] << 8) | p[i + 1];

		if (u >= 0xD800 && u <= 0xDBFF && i + 3 < nbytes) {
			unsigned u2 = ((unsigned)p[i + 2] << 8) | p[i + 3];

			if (u2 >= 0xDC00 && u2 <= 0xDFFF) {
				unsigned cp = 0x10000 + ((u - 0xD800) << 10) +
					      (u2 - 0xDC00);
				utf8_encode(out, cp);
				i += 2;
				continue;
			}
		}
		if (u >= 0xD800 && u <= 0xDFFF)
			u = 0xFFFD;
		utf8_encode(out, u);
	}
}

static int decode_pdu(const char *hex, struct sms_dec *m)
{
	uint8_t b[512];
	int n, pos, smsc_oct, fo, mti, dcs = 0, udl = 0, udhi;
	const uint8_t *ud = NULL;
	int ud_avail = 0;

	memset(m, 0, sizeof(*m));
	sb_init(&m->text);

	n = hex2bytes(hex, b, sizeof(b));
	if (n < 2) {
		snprintf(m->err, sizeof(m->err), "PDU 太短");
		return -1;
	}
	smsc_oct = b[0];
	pos = 1 + smsc_oct;
	if (pos >= n) {
		snprintf(m->err, sizeof(m->err), "PDU 缺少首字节");
		return -1;
	}
	fo = b[pos++];
	mti = fo & 0x03;
	udhi = (fo & 0x40) != 0;

	if (mti == 0 || mti == 1) {
		int alen, atoa, abytes, vp_bytes = 0;

		if (mti == 1) {
			if (pos >= n)
				goto bad;
			pos++;
		}
		if (pos + 2 > n)
			goto bad;
		alen = b[pos++];
		atoa = b[pos++];
		abytes = (alen + 1) / 2;
		if (pos + abytes > n)
			goto bad;
		decode_addr(b + pos, alen, atoa, m->sender, sizeof(m->sender));
		pos += abytes;
		if (pos + 2 > n)
			goto bad;
		pos++;
		dcs = b[pos++];
		m->dcs = dcs;
		m->encoding = dcs_encoding(dcs);
		if (mti == 0) {
			if (pos + 7 > n)
				goto bad;
			decode_scts(b + pos, m->scts, sizeof(m->scts));
			pos += 7;
		} else {
			int vpf = (fo >> 3) & 3;

			vp_bytes = vpf == 0 ? 0 : (vpf == 2 ? 1 : (vpf == 1 ? 2 : 7));
			if (pos + vp_bytes > n)
				goto bad;
			pos += vp_bytes;
			m->scts[0] = 0;
		}
		if (pos >= n)
			goto bad;
		udl = b[pos++];
		ud = b + pos;
		ud_avail = n - pos;
	} else {
		m->encoding = ENC_GSM7;
		sb_adds(&m->text, "[状态报告/非文本短信]");
		return 0;
	}

	if (udhi && ud_avail >= 1) {
		int udhl = ud[0];
		int lim = 1 + udhl;
		int i = 1;

		if (lim > ud_avail)
			lim = ud_avail;
		while (i + 1 < lim) {
			int iei = ud[i], iel = ud[i + 1];

			if (i + 2 + iel > lim)
				break;
			if (iei == 0x00 && iel == 3) {
				m->has_concat = 1;
				m->concat_ref = ud[i + 2];
				m->concat_total = ud[i + 3];
				m->concat_seq = ud[i + 4];
			} else if (iei == 0x08 && iel == 4) {
				m->has_concat = 1;
				m->concat_ref = (ud[i + 2] << 8) | ud[i + 3];
				m->concat_total = ud[i + 4];
				m->concat_seq = ud[i + 5];
			}
			i += 2 + iel;
		}
	}

	if (m->encoding == ENC_GSM7) {
		int septets = udl;
		int bit_off = 0;
		int hdr_oct = 0;
		uint8_t sept[256];
		int k, i;

		if (udhi) {
			hdr_oct = 1 + (ud_avail >= 1 ? ud[0] : 0);
			{
				int hdr_sept = (hdr_oct * 8 + 6) / 7;

				if (hdr_sept > septets)
					hdr_sept = septets;
				septets -= hdr_sept;
			}
			bit_off = hdr_oct * 8;
		}
		if (septets > (int)sizeof(sept))
			septets = (int)sizeof(sept);
		k = gsm7_unpack(ud, ud_avail, bit_off, septets, sept);
		for (i = 0; i < k; i++) {
			if (sept[i] == 0x1B) {
				if (i + 1 < k) {
					unsigned cp = gsm7_ext_cp(sept[++i]);

					utf8_encode(&m->text, cp ? cp : '?');
				} else {
					utf8_encode(&m->text, ' ');
				}
			} else {
				utf8_encode(&m->text, gsm7_basic[sept[i] & 0x7F]);
			}
		}
	} else if (m->encoding == ENC_UCS2) {
		int hdr_oct = 0;
		int len = udl;

		if (udhi)
			hdr_oct = 1 + (ud_avail >= 1 ? ud[0] : 0);
		if (len > ud_avail)
			len = ud_avail;
		if (len > hdr_oct)
			utf16be_to_utf8(ud + hdr_oct, len - hdr_oct, &m->text);
	} else {
		int hdr_oct = 0;
		int len = udl;
		int i;

		if (udhi)
			hdr_oct = 1 + (ud_avail >= 1 ? ud[0] : 0);
		if (len > ud_avail)
			len = ud_avail;
		for (i = hdr_oct; i < len; i++)
			sb_addf(&m->text, "%02X", ud[i]);
	}
	return 0;

bad:
	snprintf(m->err, sizeof(m->err), "PDU 解析失败");
	return -1;
}

static void json_decoded_fields(struct sbuf *b, const struct sms_dec *m)
{
	sb_adds(b, "\"sender\":");
	sb_json_str(b, m->sender);
	sb_adds(b, ",\"scts\":");
	sb_json_str(b, m->scts);
	sb_adds(b, ",\"dcs\":");
	sb_addf(b, "%d", m->dcs);
	sb_adds(b, ",\"encoding\":");
	sb_json_str(b, m->encoding == ENC_UCS2 ? "ucs2" :
		       (m->encoding == ENC_8BIT ? "8bit" : "gsm7"));
	sb_adds(b, ",\"text\":");
	sb_json_str(b, m->text.p ? m->text.p : "");
	sb_adds(b, ",\"concat\":");
	if (m->has_concat)
		sb_addf(b, "{\"ref\":%d,\"total\":%d,\"seq\":%d}",
			m->concat_ref, m->concat_total, m->concat_seq);
	else
		sb_adds(b, "null");
}

struct sms_enc {
	struct sbuf pdu_hex;
	int tpdu_len;
	const char *enc;
	int chars;
	int septets;
	int too_long;
	char err[160];
};

static int norm_number(const char *in, char *out, size_t outsz, int *toa)
{
	size_t n = 0;
	const char *p = in;
	int plus = 0;

	while (*p == ' ' || *p == '\t')
		p++;
	if (*p == '+') {
		plus = 1;
		p++;
	}
	for (; *p; p++) {
		if (*p == ' ' || *p == '-' || *p == '(' || *p == ')')
			continue;
		if (*p < '0' || *p > '9')
			return -1;
		if (n + 1 >= outsz)
			return -1;
		out[n++] = *p;
	}
	out[n] = 0;
	if (n == 0)
		return -1;
	*toa = plus ? 0x91 : 0x81;
	return (int)n;
}

static int pack_addr(const char *digits, int len, uint8_t *out)
{
	int i;
	int bytes = (len + 1) / 2;

	for (i = 0; i < bytes; i++) {
		int lo = digits[2 * i] - '0';
		int hi = (2 * i + 1 < len) ? (digits[2 * i + 1] - '0') : 0x0F;

		out[i] = (uint8_t)((hi << 4) | lo);
	}
	return bytes;
}

static int encode_submit(const char *number, const char *text,
			 const char *smsc, struct sms_enc *e)
{
	uint8_t pdu[512];
	int plen = 0, tpd_start;
	char num[64], sc[64];
	int num_toa = 0, num_len, da_bytes;
	uint8_t da[32];
	unsigned cps[2048];
	int ncp = 0, gsm = 1, chars, septets = 0, units = 0;
	uint8_t septbuf[512];
	size_t tl = strlen(text), i = 0;
	int k;

	memset(e, 0, sizeof(*e));
	sb_init(&e->pdu_hex);

	if (!text || !*text) {
		snprintf(e->err, sizeof(e->err), "短信内容不能为空");
		return -1;
	}
	num_len = norm_number(number, num, sizeof(num), &num_toa);
	if (num_len < 0) {
		snprintf(e->err, sizeof(e->err), "号码格式不正确（只能填数字，国际号码可带 +）");
		return -1;
	}
	if (num_len > 20) {
		snprintf(e->err, sizeof(e->err), "号码过长");
		return -1;
	}
	da_bytes = pack_addr(num, num_len, da);

	if (smsc && *smsc) {
		int sc_toa = 0, sc_len, sc_bytes;
		uint8_t scb[32];

		sc_len = norm_number(smsc, sc, sizeof(sc), &sc_toa);
		if (sc_len < 0) {
			snprintf(e->err, sizeof(e->err), "短信中心号码格式不正确");
			return -1;
		}
		sc_bytes = pack_addr(sc, sc_len, scb);
		pdu[plen++] = (uint8_t)(1 + sc_bytes);
		pdu[plen++] = (uint8_t)sc_toa;
		memcpy(pdu + plen, scb, sc_bytes);
		plen += sc_bytes;
	} else {
		pdu[plen++] = 0x00;
	}

	while (i < tl && ncp < (int)(sizeof(cps) / sizeof(cps[0]))) {
		size_t used = 0;
		unsigned cp = utf8_decode((const unsigned char *)text + i, tl - i, &used);

		i += used;
		cps[ncp++] = cp;
	}
	chars = ncp;

	for (k = 0; k < ncp; k++) {
		int ext = 0;

		if (gsm7_encode_cp(cps[k], &ext) < 0) {
			gsm = 0;
			break;
		}
	}
	if (gsm) {
		for (k = 0; k < ncp; k++) {
			int ext = 0;
			int v = gsm7_encode_cp(cps[k], &ext);

			if (septets + 2 >= (int)sizeof(septbuf))
				break;
			if (ext)
				septbuf[septets++] = 0x1B;
			septbuf[septets++] = (uint8_t)v;
		}
		if (septets > 160) {
			e->too_long = 1;
			snprintf(e->err, sizeof(e->err),
				 "内容过长：最多 160 个 GSM 字符（部分符号占 2 位），当前 %d 位；暂不支持分条发送",
				 septets);
			return -1;
		}
	} else {
		for (k = 0; k < ncp; k++)
			units += cps[k] > 0xFFFF ? 2 : 1;
		if (units > 70) {
			e->too_long = 1;
			snprintf(e->err, sizeof(e->err),
				 "内容过长：中文/Unicode 短信最多 70 字，当前 %d 字；暂不支持分条发送",
				 units);
			return -1;
		}
	}

	tpd_start = plen;
	pdu[plen++] = 0x11;
	pdu[plen++] = 0x00;
	pdu[plen++] = (uint8_t)num_len;
	pdu[plen++] = (uint8_t)num_toa;
	memcpy(pdu + plen, da, da_bytes);
	plen += da_bytes;
	pdu[plen++] = 0x00;
	pdu[plen++] = gsm ? 0x00 : 0x08;
	pdu[plen++] = 0xAA;
	if (gsm) {
		uint8_t packed[256];
		int pbytes = gsm7_pack(septbuf, septets, packed);

		pdu[plen++] = (uint8_t)septets;
		memcpy(pdu + plen, packed, pbytes);
		plen += pbytes;
	} else {
		pdu[plen++] = (uint8_t)(units * 2);
		for (k = 0; k < ncp; k++) {
			unsigned cp = cps[k];

			if (cp > 0xFFFF) {
				unsigned v = cp - 0x10000;
				unsigned hi = 0xD800 + (v >> 10);
				unsigned lo = 0xDC00 + (v & 0x3FF);

				pdu[plen++] = (uint8_t)(hi >> 8);
				pdu[plen++] = (uint8_t)(hi & 0xFF);
				pdu[plen++] = (uint8_t)(lo >> 8);
				pdu[plen++] = (uint8_t)(lo & 0xFF);
			} else {
				pdu[plen++] = (uint8_t)(cp >> 8);
				pdu[plen++] = (uint8_t)(cp & 0xFF);
			}
		}
	}
	e->tpdu_len = plen - tpd_start;
	bytes2hex(&e->pdu_hex, pdu, plen);
	e->enc = gsm ? "gsm7" : "ucs2";
	e->chars = chars;
	e->septets = gsm ? septets : units * 2;
	return 0;
}

static int fd = -1;

static long long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

struct atresp {
	struct sbuf lines;
	int ok;
	int err;
	int prompt;
	char errline[160];
	int cme4;
};

static int open_raw(const char *dev)
{
	struct termios t;

	fd = open(dev, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (fd < 0)
		return -1;
	if (tcgetattr(fd, &t) < 0) {
		close(fd);
		fd = -1;
		return -1;
	}
	cfmakeraw(&t);
	t.c_cflag |= (CLOCAL | CREAD);
	t.c_cflag &= ~CRTSCTS;
	cfsetispeed(&t, B115200);
	cfsetospeed(&t, B115200);
	t.c_cc[VMIN] = 0;
	t.c_cc[VTIME] = 0;
	if (tcsetattr(fd, TCSANOW, &t) < 0) {
		close(fd);
		fd = -1;
		return -1;
	}
	tcflush(fd, TCIFLUSH);
	return 0;
}

static int write_all(const char *buf, size_t len)
{
	size_t off = 0;

	while (off < len) {
		ssize_t w = write(fd, buf + off, len - off);

		if (w > 0) {
			off += (size_t)w;
			continue;
		}
		if (w < 0 && errno == EINTR)
			continue;
		if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
			usleep(10000);
			continue;
		}
		return -1;
	}
	return 0;
}

static void trim_line(char *s)
{
	int n = (int)strlen(s);

	while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n' ||
			 s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = 0;
	while (*s == ' ' || *s == '\t')
		memmove(s, s + 1, strlen(s));
}

static int is_cme4(const char *s)
{
	return strstr(s, "CME ERROR: 4") || strstr(s, "CMS ERROR: 4");
}

static int is_cme_any(const char *s)
{
	return strstr(s, "CME ERROR") || strstr(s, "CMS ERROR");
}

static void at_read_loop(int timeout_ms, int want_prompt, const char *echo,
			 struct atresp *r)
{
	char line[1024];
	int ll = 0;
	long long end = now_ms() + timeout_ms;

	while (now_ms() < end && !r->ok && !r->err) {
		fd_set rf;
		struct timeval tv;
		char buf[1024];
		int n, i, left;

		left = (int)(end - now_ms());
		if (left < 0)
			left = 0;
		if (left > 150)
			left = 150;
		FD_ZERO(&rf);
		FD_SET(fd, &rf);
		tv.tv_sec = left / 1000;
		tv.tv_usec = (left % 1000) * 1000;
		if (select(fd + 1, &rf, NULL, NULL, &tv) <= 0)
			continue;
		n = (int)read(fd, buf, sizeof(buf));
		if (n <= 0)
			continue;
		for (i = 0; i < n; i++) {
			char c = buf[i];

			if (c == '>' && want_prompt) {
				r->prompt = 1;
				return;
			}
			if (c == '\r' || c == '\n') {
				if (ll <= 0)
					continue;
				line[ll] = 0;
				ll = 0;
				trim_line(line);
				if (!line[0])
					continue;
				if (echo && !strcmp(line, echo))
					continue;
				if (is_cme4(line)) {
					r->cme4++;
					continue;
				}
				if (!strcmp(line, "OK")) {
					r->ok = 1;
					sb_adds(&r->lines, "OK\n");
					return;
				}
				if (!strcmp(line, "ERROR") || is_cme_any(line)) {
					r->err = 1;
					snprintf(r->errline, sizeof(r->errline), "%.150s", line);
					sb_adds(&r->lines, line);
					sb_addc(&r->lines, '\n');
					return;
				}
				sb_adds(&r->lines, line);
				sb_addc(&r->lines, '\n');
			} else if (ll < (int)sizeof(line) - 1) {
				line[ll++] = c;
			}
		}
	}
}

static void at_xfer(const char *cmd, int timeout_ms, int want_prompt,
		    struct atresp *r)
{
	char out[1100];
	int len;

	memset(r, 0, sizeof(*r));
	sb_init(&r->lines);
	if (fd < 0)
		return;
	tcflush(fd, TCIFLUSH);
	len = snprintf(out, sizeof(out), "%s\r", cmd);
	if (len > 0)
		write_all(out, (size_t)len);
	at_read_loop(timeout_ms, want_prompt, cmd, r);
}

static int at_cmd(const char *cmd, int timeout_ms, struct atresp *out)
{
	int attempt;
	struct atresp r;

	memset(&r, 0, sizeof(r));
	for (attempt = 0; attempt < 3; attempt++) {
		at_xfer(cmd, timeout_ms, 0, &r);
		if (r.ok || r.err)
			break;
		sb_free(&r.lines);
		usleep(250000);
	}
	*out = r;
	return r.ok ? 0 : 1;
}

static void at_wait(int timeout_ms, struct atresp *r)
{
	memset(r, 0, sizeof(*r));
	sb_init(&r->lines);
	at_read_loop(timeout_ms, 0, NULL, r);
}

static char *next_line(char **pp)
{
	char *p = *pp;
	char *nl;

	if (!p || !*p)
		return NULL;
	nl = strchr(p, '\n');
	if (nl) {
		*nl = 0;
		*pp = nl + 1;
	} else {
		*pp = p + strlen(p);
	}
	return p;
}

static void parse_stat_alpha(const char *p, int *stat, char *alpha, size_t alphasz)
{
	char *end;

	alpha[0] = 0;
	while (*p == ' ')
		p++;
	*stat = (int)strtol(p, &end, 10);
	if (end == p) {
		*stat = 0;
		return;
	}
	p = end;
	if (*p == ',') {
		size_t n = 0;

		p++;
		while (*p == ' ')
			p++;
		if (*p == '"') {
			p++;
			while (*p && *p != '"') {
				if (*p == '\\' && p[1])
					p++;
				if (n + 1 < alphasz)
					alpha[n++] = *p;
				p++;
			}
			alpha[n] = 0;
		} else {
			while (*p && *p != ',' && n + 1 < alphasz)
				alpha[n++] = *p++;
			while (n > 0 && (alpha[n - 1] == ' ' || alpha[n - 1] == '\r'))
				n--;
			alpha[n] = 0;
		}
	}
}

static int parse_cmgl_line(const char *line, int *idx, int *stat,
			   char *alpha, size_t alphasz)
{
	const char *p = strchr(line, ':');
	char *end;

	if (!p)
		return -1;
	p++;
	while (*p == ' ')
		p++;
	*idx = (int)strtol(p, &end, 10);
	if (end == p)
		return -1;
	p = end;
	if (*p == ',')
		p++;
	parse_stat_alpha(p, stat, alpha, alphasz);
	return 0;
}

static int parse_cmgr_line(const char *line, int *stat, char *alpha, size_t alphasz)
{
	const char *p = strchr(line, ':');

	if (!p)
		return -1;
	parse_stat_alpha(p + 1, stat, alpha, alphasz);
	return 0;
}

static void emit_simple_fail(const char *msg)
{
	struct sbuf b;

	sb_init(&b);
	sb_adds(&b, "{\"ok\":false,\"msg\":");
	sb_json_str(&b, msg);
	sb_adds(&b, "}\n");
	fputs(b.p, stdout);
	sb_free(&b);
}

static void emit_at_fail(const char *prefix, const struct atresp *r)
{
	char msg[256];

	snprintf(msg, sizeof(msg), "%s%s%s", prefix,
		 (r && r->err && r->errline[0]) ? "：" : "：模组无应答（超时）",
		 (r && r->err && r->errline[0]) ? r->errline : "");
	emit_simple_fail(msg);
}

static int cmd_list(int argc, char **argv)
{
	const char *dev;
	int timeout = 8000;
	struct atresp r;
	struct sbuf out, msgs;
	char *pp, *line;
	int pend = 0, pidx = 0, pstat = 0, count = 0;
	char palpha[128] = "";

	if (argc < 3) {
		emit_simple_fail("用法：c2000-sms list <dev> [timeout_ms]");
		return 2;
	}
	dev = argv[2];
	if (argc >= 4)
		timeout = atoi(argv[3]);
	if (timeout < 2000)
		timeout = 2000;
	if (timeout > 30000)
		timeout = 30000;

	if (open_raw(dev) < 0) {
		struct sbuf b;

		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"msg\":\"打不开 AT 口 ");
		sb_json_str(&b, dev);
		sb_adds(&b, "\"}");
		puts(b.p);
		sb_free(&b);
		return 2;
	}

	if (at_cmd("AT+CMGF=0", 3000, &r) != 0) {
		emit_at_fail("设置 PDU 模式失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		return 1;
	}
	sb_free(&r.lines);

	if (at_cmd("AT+CMGL=4", timeout, &r) != 0) {
		emit_at_fail("读取短信列表失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		return 1;
	}

	sb_init(&out);
	sb_init(&msgs);
	pp = r.lines.p;
	while ((line = next_line(&pp))) {
		if (!strncmp(line, "+CMGL:", 6)) {
			pend = 1;
			parse_cmgl_line(line, &pidx, &pstat, palpha, sizeof(palpha));
			continue;
		}
		if (line[0] == '+')
			continue;
		if (pend && is_hex_line(line)) {
			struct sms_dec m;

			pend = 0;
			if (count)
				sb_addc(&msgs, ',');
			sb_adds(&msgs, "{\"idx\":");
			sb_addf(&msgs, "%d,\"stat\":%d,\"alpha\":", pidx, pstat);
			sb_json_str(&msgs, palpha);
			if (decode_pdu(line, &m) == 0) {
				sb_addc(&msgs, ',');
				json_decoded_fields(&msgs, &m);
			} else {
				sb_adds(&msgs, ",\"sender\":\"\",\"scts\":\"\",\"dcs\":0,"
						"\"encoding\":\"gsm7\",\"text\":\"\",\"concat\":null,"
						"\"error\":");
				sb_json_str(&msgs, m.err);
			}
			sb_addc(&msgs, '}');
			sb_free(&m.text);
			count++;
		}
	}

	sb_adds(&out, "{\"ok\":true,\"count\":");
	sb_addf(&out, "%d,\"messages\":[", count);
	sb_addn(&out, msgs.p ? msgs.p : "", msgs.len);
	sb_adds(&out, "]}");
	puts(out.p);

	sb_free(&out);
	sb_free(&msgs);
	sb_free(&r.lines);
	close(fd);
	fd = -1;
	return 0;
}

static int cmd_read(int argc, char **argv)
{
	const char *dev;
	int idx, timeout = 6000, stat = 0, found = 0;
	char alpha[128] = "";
	char pdu[1024] = "";
	struct atresp r;
	char cmd[64];
	char *pp, *line;
	struct sms_dec m;
	struct sbuf out;

	if (argc < 4) {
		emit_simple_fail("用法：c2000-sms read <dev> <idx> [timeout_ms]");
		return 2;
	}
	dev = argv[2];
	idx = atoi(argv[3]);
	if (argc >= 5)
		timeout = atoi(argv[4]);
	if (timeout < 2000)
		timeout = 2000;
	if (timeout > 30000)
		timeout = 30000;

	if (open_raw(dev) < 0) {
		struct sbuf b;

		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"msg\":\"打不开 AT 口 ");
		sb_json_str(&b, dev);
		sb_adds(&b, "\"}");
		puts(b.p);
		sb_free(&b);
		return 2;
	}
	if (at_cmd("AT+CMGF=0", 3000, &r) != 0) {
		emit_at_fail("设置 PDU 模式失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		return 1;
	}
	sb_free(&r.lines);

	snprintf(cmd, sizeof(cmd), "AT+CMGR=%d", idx);
	if (at_cmd(cmd, timeout, &r) != 0) {
		emit_at_fail("读取短信失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		return 1;
	}

	pp = r.lines.p;
	while ((line = next_line(&pp))) {
		if (!strncmp(line, "+CMGR:", 6)) {
			parse_cmgr_line(line, &stat, alpha, sizeof(alpha));
			continue;
		}
		if (is_hex_line(line) && line[0] != '+') {
			snprintf(pdu, sizeof(pdu), "%s", line);
			found = 1;
		}
	}
	sb_free(&r.lines);
	close(fd);
	fd = -1;

	if (!found) {
		emit_simple_fail("该位置没有短信或已被删除");
		return 1;
	}

	sb_init(&out);
	if (decode_pdu(pdu, &m) == 0) {
		sb_adds(&out, "{\"ok\":true,\"idx\":");
		sb_addf(&out, "%d,\"stat\":%d,\"alpha\":", idx, stat);
		sb_json_str(&out, alpha);
		sb_addc(&out, ',');
		json_decoded_fields(&out, &m);
		sb_addc(&out, '}');
	} else {
		sb_adds(&out, "{\"ok\":false,\"msg\":");
		sb_json_str(&out, m.err);
		sb_addc(&out, '}');
	}
	puts(out.p);
	sb_free(&out);
	sb_free(&m.text);
	return 0;
}

static int cmd_del(int argc, char **argv)
{
	const char *dev;
	struct atresp r;
	struct sbuf okids, fails;
	int i, nok = 0, nfail = 0;

	if (argc < 4) {
		emit_simple_fail("用法：c2000-sms del <dev> <idx> [idx...]");
		return 2;
	}
	dev = argv[2];
	if (open_raw(dev) < 0) {
		struct sbuf b;

		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"msg\":\"打不开 AT 口 ");
		sb_json_str(&b, dev);
		sb_adds(&b, "\"}");
		puts(b.p);
		sb_free(&b);
		return 2;
	}
	if (at_cmd("AT+CMGF=0", 3000, &r) != 0) {
		emit_at_fail("设置 PDU 模式失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		return 1;
	}
	sb_free(&r.lines);

	sb_init(&okids);
	sb_init(&fails);
	for (i = 3; i < argc; i++) {
		char cmd[64];
		int idx = atoi(argv[i]);

		snprintf(cmd, sizeof(cmd), "AT+CMGD=%d", idx);
		if (at_cmd(cmd, 5000, &r) == 0) {
			if (nok)
				sb_addc(&okids, ',');
			sb_addf(&okids, "%d", idx);
			nok++;
		} else {
			if (nfail)
				sb_addc(&fails, ',');
			sb_addf(&fails, "%d", idx);
			nfail++;
		}
		sb_free(&r.lines);
	}

	{
		struct sbuf out;

		sb_init(&out);
		sb_adds(&out, "{\"ok\":");
		sb_adds(&out, nfail == 0 ? "true" : "false");
		sb_adds(&out, ",\"deleted\":[");
		sb_addn(&out, okids.p ? okids.p : "", okids.len);
		sb_adds(&out, "],\"failed\":[");
		sb_addn(&out, fails.p ? fails.p : "", fails.len);
		sb_adds(&out, "]");
		if (nfail > 0) {
			sb_adds(&out, ",\"msg\":\"有 ");
			sb_addf(&out, "%d 条删除失败（可能已被删除或索引无效）\"", nfail);
		}
		sb_adds(&out, "}");
		puts(out.p);
		sb_free(&out);
	}
	sb_free(&okids);
	sb_free(&fails);
	close(fd);
	fd = -1;
	return nfail == 0 ? 0 : 1;
}

static int query_sca(char *out, size_t outsz)
{
	struct atresp r;
	char *p, *q;
	int ok = 0;

	if (at_cmd("AT+CSCA?", 3000, &r) == 0) {
		p = strstr(r.lines.p ? r.lines.p : "", "+CSCA:");
		if (p && (p = strchr(p, '"'))) {
			p++;
			q = strchr(p, '"');
			if (q) {
				size_t n = (size_t)(q - p);

				if (n + 2 < outsz) {
					memcpy(out, p, n);
					out[n] = 0;
					q = strchr(q, ',');
					if (q && atoi(q + 1) == 145 && out[0] != '+') {
						memmove(out + 1, out, n + 1);
						out[0] = '+';
					}
					if (out[0])
						ok = 1;
				}
			}
		}
		sb_free(&r.lines);
	}
	return ok;
}

static int cmd_send(int argc, char **argv)
{
	const char *dev, *number, *text, *smsc = NULL;
	int timeout = 20000;
	struct sms_enc e;
	struct atresp r;
	char cmd[64];
	char sca[64] = "";
	char *payload;
	size_t plen;

	if (argc < 6) {
		emit_simple_fail("用法：c2000-sms send <dev> <timeout_ms> <number> <text> [smsc]");
		return 2;
	}
	dev = argv[2];
	timeout = atoi(argv[3]);
	if (timeout < 5000)
		timeout = 5000;
	if (timeout > 60000)
		timeout = 60000;
	number = argv[4];
	text = argv[5];
	if (argc >= 7 && argv[6][0] && strcmp(argv[6], "-") != 0)
		smsc = argv[6];

	if (encode_submit(number, text, smsc, &e) != 0) {
		struct sbuf b;

		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"too_long\":");
		sb_adds(&b, e.too_long ? "true" : "false");
		sb_adds(&b, ",\"msg\":");
		sb_json_str(&b, e.err);
		sb_adds(&b, "}");
		puts(b.p);
		sb_free(&b);
		sb_free(&e.pdu_hex);
		return 1;
	}

	if (open_raw(dev) < 0) {
		struct sbuf b;

		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"msg\":\"打不开 AT 口 ");
		sb_json_str(&b, dev);
		sb_adds(&b, "\"}");
		puts(b.p);
		sb_free(&b);
		sb_free(&e.pdu_hex);
		return 2;
	}

	if (at_cmd("AT+CMGF=0", 3000, &r) != 0) {
		emit_at_fail("设置 PDU 模式失败", &r);
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		sb_free(&e.pdu_hex);
		return 1;
	}
	sb_free(&r.lines);

	if (!smsc) {
		if (query_sca(sca, sizeof(sca)))
			smsc = sca;
	}

	if (smsc) {
		struct sms_enc e2;

		if (encode_submit(number, text, smsc, &e2) == 0) {
			sb_free(&e.pdu_hex);
			e = e2;
		} else {
			sb_free(&e2.pdu_hex);
		}
	}

	snprintf(cmd, sizeof(cmd), "AT+CMGS=%d", e.tpdu_len);
	at_xfer(cmd, 5000, 1, &r);
	if (!r.prompt) {
		if (r.err && r.errline[0])
			emit_at_fail("模组拒绝发送", &r);
		else
			emit_simple_fail("模组未进入发送状态（未收到 > 提示）");
		sb_free(&r.lines);
		close(fd);
		fd = -1;
		sb_free(&e.pdu_hex);
		return 1;
	}
	sb_free(&r.lines);

	usleep(20000);
	plen = e.pdu_hex.len + 1;
	payload = (char *)malloc(plen);
	if (!payload) {
		emit_simple_fail("内存不足");
		close(fd);
		fd = -1;
		sb_free(&e.pdu_hex);
		return 1;
	}
	memcpy(payload, e.pdu_hex.p, e.pdu_hex.len);
	payload[e.pdu_hex.len] = 0x1A;
	if (write_all(payload, plen) != 0) {
		emit_simple_fail("写串口失败");
		free(payload);
		close(fd);
		fd = -1;
		sb_free(&e.pdu_hex);
		return 1;
	}
	free(payload);

	at_wait(timeout, &r);
	if (r.ok) {
		int ref = -1;
		char *p = strstr(r.lines.p ? r.lines.p : "", "+CMGS:");

		if (p)
			ref = atoi(p + 6);
		{
			struct sbuf b;

			sb_init(&b);
			sb_adds(&b, "{\"ok\":true,\"ref\":");
			sb_addf(&b, "%d,\"encoding\":", ref);
			sb_json_str(&b, e.enc);
			sb_adds(&b, ",\"chars\":");
			sb_addf(&b, "%d,\"pdu\":", e.chars);
			sb_json_str(&b, e.pdu_hex.p ? e.pdu_hex.p : "");
			sb_adds(&b, "}");
			puts(b.p);
			sb_free(&b);
		}
	} else if (r.err) {
		emit_at_fail("发送失败", &r);
	} else {
		emit_simple_fail("发送超时：模组未返回结果（短信可能已发出，请稍后在已发送/话单确认）");
	}
	sb_free(&r.lines);
	close(fd);
	fd = -1;
	sb_free(&e.pdu_hex);
	return r.ok ? 0 : 1;
}

static int cmd_encode(int argc, char **argv)
{
	struct sms_enc e;
	struct sbuf b;

	if (argc < 4) {
		emit_simple_fail("用法：c2000-sms encode <number> <text> [smsc]");
		return 2;
	}
	if (encode_submit(argv[2], argv[3],
			  argc >= 5 && argv[4][0] ? argv[4] : NULL, &e) != 0) {
		sb_init(&b);
		sb_adds(&b, "{\"ok\":false,\"too_long\":");
		sb_adds(&b, e.too_long ? "true" : "false");
		sb_adds(&b, ",\"msg\":");
		sb_json_str(&b, e.err);
		sb_adds(&b, "}");
		puts(b.p);
		sb_free(&b);
		sb_free(&e.pdu_hex);
		return 1;
	}
	sb_init(&b);
	sb_adds(&b, "{\"ok\":true,\"pdu\":");
	sb_json_str(&b, e.pdu_hex.p ? e.pdu_hex.p : "");
	sb_addf(&b, ",\"tpdu_len\":%d,\"encoding\":", e.tpdu_len);
	sb_json_str(&b, e.enc);
	sb_addf(&b, ",\"chars\":%d,\"septets\":%d}", e.chars, e.septets);
	puts(b.p);
	sb_free(&b);
	sb_free(&e.pdu_hex);
	return 0;
}

static int cmd_decode(int argc, char **argv)
{
	struct sms_dec m;
	struct sbuf b;
	int idx = -1, stat = -1;

	if (argc < 3) {
		emit_simple_fail("用法：c2000-sms decode <pdu_hex> [idx] [stat]");
		return 2;
	}
	if (argc >= 4)
		idx = atoi(argv[3]);
	if (argc >= 5)
		stat = atoi(argv[4]);
	sb_init(&b);
	if (decode_pdu(argv[2], &m) != 0) {
		sb_adds(&b, "{\"ok\":false,\"msg\":");
		sb_json_str(&b, m.err);
		sb_adds(&b, "}");
		puts(b.p);
		sb_free(&b);
		sb_free(&m.text);
		return 1;
	}
	sb_adds(&b, "{\"ok\":true,\"idx\":");
	sb_addf(&b, "%d,\"stat\":%d,\"alpha\":\"\",", idx, stat);
	json_decoded_fields(&b, &m);
	sb_adds(&b, "}");
	puts(b.p);
	sb_free(&b);
	sb_free(&m.text);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr,
			"usage: %s list <dev> [timeout_ms]\n"
			"       %s read <dev> <idx> [timeout_ms]\n"
			"       %s del <dev> <idx> [idx...]\n"
			"       %s send <dev> <timeout_ms> <number> <text> [smsc]\n"
			"       %s encode <number> <text> [smsc]\n"
			"       %s decode <pdu_hex> [idx] [stat]\n",
			argv[0], argv[0], argv[0], argv[0], argv[0], argv[0]);
		return 2;
	}
	if (!strcmp(argv[1], "list"))
		return cmd_list(argc, argv);
	if (!strcmp(argv[1], "read"))
		return cmd_read(argc, argv);
	if (!strcmp(argv[1], "del"))
		return cmd_del(argc, argv);
	if (!strcmp(argv[1], "send"))
		return cmd_send(argc, argv);
	if (!strcmp(argv[1], "encode"))
		return cmd_encode(argc, argv);
	if (!strcmp(argv[1], "decode"))
		return cmd_decode(argc, argv);
	fprintf(stderr, "unknown mode: %s\n", argv[1]);
	return 2;
}
