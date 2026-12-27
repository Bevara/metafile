/*
 *  The records of an EMF file - see gdi.h. After [MS-EMF].
 */

#include "gdi.h"
#include "metafile.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned int u16(const u8 *p) { return p[0] | (unsigned int)p[1] << 8; }
static unsigned int u32(const u8 *p) { return u16(p) | u16(p + 2) << 16; }
static double i16(const u8 *p) { return (double)(short)u16(p); }
static double i32(const u8 *p) { return (double)(int)u32(p); }

static double f32(const u8 *p)
{
	const unsigned int v = u32(p);
	float f;
	memcpy(&f, &v, 4);
	return f == f && fabs(f) < 1e12 ? f : 0;
}

static unsigned int rgb(const u8 *p) { return (unsigned int)p[0] << 16 | (unsigned int)p[1] << 8 | p[2]; }

static Pt point(const u8 *p, int shorts)
{
	Pt q;
	q.x = shorts ? i16(p) : i32(p);
	q.y = shorts ? i16(p + 2) : i32(p + 4);
	return q;
}

typedef struct
{
	Gdi *g;
	int plus;              /* EMF+ records were seen */
	double device[2], mm[2];
} Emf;

/* Lines or curves through n points. to: they go on from where it is. */
static void run(Gdi *g, const u8 *p, size_t n, int shorts, int curve, int to, int closed)
{
	const size_t step = shorts ? 4 : 8;
	const Pt at = g->s.at;
	size_t i = 0;
	Pt c[3];
	if (!n)
		return;
	if (!to)
		gdi_move(g, point(p + step * i++, shorts));
	if (curve)
		for (; i + 3 <= n; i += 3)
		{
			c[0] = point(p + step * i, shorts);
			c[1] = point(p + step * (i + 1), shorts);
			c[2] = point(p + step * (i + 2), shorts);
			gdi_bezier(g, c);
		}
	else
		for (; i < n; i++)
			gdi_line(g, point(p + step * i, shorts));
	if (closed)
		gdi_close(g);
	if (!to)
		gdi_move(g, at);
}

static void poly(Gdi *g, const u8 *r, size_t size, int shorts, int curve, int to, int closed)
{
	size_t n;
	if (size < 28)
		return;
	n = u32(r + 24);
	if (n > (size - 28) / (shorts ? 4 : 8))
		n = (size - 28) / (shorts ? 4 : 8);
	if (!to || !g->in_path)
		gdi_begin(g);
	run(g, r + 28, n, shorts, curve, to, closed);
	gdi_end(g, closed ? 3 : 1);
}

static void polypoly(Gdi *g, const u8 *r, size_t size, int shorts, int closed)
{
	const size_t step = shorts ? 4 : 8;
	size_t n, i, at, k;
	if (size < 32)
		return;
	n = u32(r + 24);
	if (n > (size - 32) / 4)
		return;
	at = 32 + 4 * n;
	gdi_begin(g);
	for (i = 0; i < n; i++)
	{
		k = u32(r + 32 + 4 * i);
		if (k > (size - at) / step)
			break;
		run(g, r + at, k, shorts, 0, 0, closed);
		at += k * step;
	}
	gdi_end(g, closed ? 3 : 1);
}

static void polydraw(Gdi *g, const u8 *r, size_t size, int shorts)
{
	const size_t step = shorts ? 4 : 8;
	size_t n, i;
	const u8 *kind;
	if (size < 28)
		return;
	n = u32(r + 24);
	if (n > (size - 28) / (step + 1))
		return;
	kind = r + 28 + n * step;
	if (!g->in_path)
		gdi_begin(g);
	for (i = 0; i < n; i++)
	{
		const Pt p = point(r + 28 + i * step, shorts);
		const int k = kind[i] & 6;
		size_t last = i;
		if (k == 6)
			gdi_move(g, p);
		else if (k == 2)
			gdi_line(g, p);
		else if (k == 4 && i + 2 < n)
		{
			Pt c[3];
			c[0] = p;
			c[1] = point(r + 28 + (i + 1) * step, shorts);
			c[2] = point(r + 28 + (i + 2) * step, shorts);
			gdi_bezier(g, c);
			i += 2;
			last = i;
		}
		if (kind[last] & 1)
			gdi_close(g);
	}
	gdi_end(g, 1);
}

static void pen(Object *o, unsigned int style, double width, const u8 *color)
{
	static const unsigned char styles[16] = {0, 1, 2, 3, 4, 5, 0, 1, 2};
	o->type = OBJ_PEN;
	o->style = styles[style & 15];
	o->width = fabs(width);
	o->cap = (int)(style >> 8 & 15);
	if (o->cap > 2) o->cap = 0;
	o->join = (int)(style >> 12 & 15);
	if (o->join > 2) o->join = 0;
	o->color = rgb(color);
}

static void brush(Object *o, unsigned int style, const u8 *color, unsigned int hatch)
{
	o->type = OBJ_BRUSH;
	o->style = style == 1 ? 1 : style == 2 ? 2 : 0;
	o->color = rgb(color);
	o->hatch = (int)(hatch < 6 ? hatch : 5);
}

static void pattern(Gdi *g, Object *o, const u8 *r, size_t size, int mono)
{
	const size_t info = u32(r + 16), ninfo = u32(r + 20), bits = u32(r + 24), nbits = u32(r + 28);
	Picture p;
	int up;
	size_t i;
	o->type = OBJ_BRUSH;
	o->style = 3;
	o->hatch = 0;
	if (info > size || ninfo > size - info || bits > size || nbits > size - bits || !gdi_dib(r + info, ninfo, r + bits, nbits, &p, &up))
		return;
	for (i = 0; mono && p.rgba && i < (size_t)p.w * p.h; i++)
	{
		const unsigned int c = p.rgba[4 * i] ? g->s.paper : g->s.ink;
		p.rgba[4 * i] = (u8)(c >> 16);
		p.rgba[4 * i + 1] = (u8)(c >> 8);
		p.rgba[4 * i + 2] = (u8)c;
	}
	o->hatch = gdi_pattern(g, &p);
	gdi_picture_free(&p);
}

static void font(Object *o, const u8 *p, size_t size)
{
	char name[33];
	int i;
	if (size < 92)
		return;
	o->type = OBJ_FONT;
	o->height = i32(p);
	o->wide = i32(p + 4);
	o->turn = i32(p + 8) / 10;
	o->weight = (int)i32(p + 16);
	o->italic = p[20];
	o->underline = p[21];
	o->strike = p[22];
	o->charset = p[23];
	o->family = (p[27] >> 4) == 1 ? 1 : (p[27] >> 4) == 3 || (p[27] & 3) == 1 ? 2 : 0;
	for (i = 0; i < 32; i++)
	{
		const unsigned int c = u16(p + 28 + 2 * i);
		name[i] = (char)(c < 128 ? c : '?');
	}
	name[32] = 0;
	gdi_font_name(o, name);
}

static void text(Gdi *g, const u8 *r, size_t size, int wide)
{
	Pt at;
	size_t n, off, dx, i, k = 0;
	unsigned int opt, *c;
	double *d = NULL, box[1][4];
	const int clip = g->s.clip;
	if (size < 76)
		return;
	at.x = i32(r + 36);
	at.y = i32(r + 40);
	n = u32(r + 44);
	off = u32(r + 48);
	opt = u32(r + 52);
	dx = u32(r + 72);
	for (i = 0; i < 4; i++)
		box[0][i] = i32(r + 56 + 4 * i);
	if (opt & 2)
		gdi_fill_rect(g, box[0][0], box[0][1], box[0][2] - box[0][0], box[0][3] - box[0][1], g->s.paper);
	if (!n || off > size || n > (size - off) / (wide ? 2 : 1))
		return;
	c = malloc(n * sizeof(*c));
	if (dx && dx < size && n * (opt & 0x2000 ? 8 : 4) <= size - dx)
		d = malloc(n * sizeof(*d));
	if (!c)
	{
		free(d);
		g->err = 1;
		return;
	}
	for (i = 0; i < n; i++, k++)
	{
		unsigned int v = wide ? u16(r + off + 2 * i) : r[off + i];
		if (d)
			d[k] = i32(r + dx + i * (opt & 0x2000 ? 8 : 4));
		if (opt & 0x10)
			/* numbers of glyphs: those of the usual fonts of Windows are in this order */
			v = v >= 3 && v < 98 ? v + 29 : 0xFFFD;
		else if (!wide)
		{
			const size_t from = i;
			v = gdi_next(&g->s.font, r + off, n, &i);
			if (d && i > from)
				d[k] += i32(r + dx + i * (opt & 0x2000 ? 8 : 4));
		}
		else if (g->s.font.symbol && v < 256)
			v = gdi_char(&g->s.font, v);
		else if (g->s.font.symbol && v >= 0xF000 && v < 0xF100)
			v = gdi_char(&g->s.font, v & 255);
		else if (v >= 0xD800 && v < 0xDC00 && i + 1 < n && (u16(r + off + 2 * i + 2) & 0xFC00) == 0xDC00)
		{
			v = 0x10000 + ((v & 0x3FF) << 10) + (u16(r + off + 2 * i + 2) & 0x3FF);
			i++;
		}
		else if (v >= 0xD800 && v < 0xE000)
			v = 0xFFFD;
		c[k] = v;
	}
	if (opt & 4)
		gdi_clip_rects(g, (const double(*)[4])box, 1, 1, 1);
	gdi_text(g, at, c, k, d);
	g->s.clip = clip;
	free(c);
	free(d);
}

static void small_text(Gdi *g, const u8 *r, size_t size)
{
	Pt at;
	size_t n, i, off = 36;
	unsigned int opt, *c;
	if (size < 36)
		return;
	at.x = i32(r + 8);
	at.y = i32(r + 12);
	n = u32(r + 16);
	opt = u32(r + 20);
	if (!(opt & 0x100))
		off += 16;
	if (!n || off > size || n > (size - off) / (opt & 0x200 ? 1 : 2))
		return;
	c = malloc(n * sizeof(*c));
	if (!c)
	{
		g->err = 1;
		return;
	}
	for (i = 0; i < n; i++)
	{
		c[i] = opt & 0x200 ? r[off + i] : u16(r + off + 2 * i);
		if (c[i] >= 0xD800 && c[i] < 0xE000)
			c[i] = 0xFFFD;
	}
	gdi_text(g, at, c, n, NULL);
	free(c);
}

/* What is done without a picture, by the third byte of the operation. */
static void blank(Gdi *g, double x, double y, double w, double h, unsigned int rop)
{
	if (rop == 0xF0)
		gdi_brush_rect(g, x, y, w, h);
	else if (rop == 0 || rop == 0xFF)
		gdi_fill_rect(g, x, y, w, h, rop ? 0xFFFFFF : 0);
}

typedef struct { double x, y, w, h, sx, sy, sw, sh; } Place;

/* at: where the four numbers that place the bitmap in the record are.
 * from_below: the part is counted from the last row of a bitmap that has it first. */
static void picture(Gdi *g, const u8 *r, size_t size, size_t at, Place q, unsigned int rop, double opacity, int alpha, long key, int from_below)
{
	const size_t info = u32(r + at), ninfo = u32(r + at + 4), bits = u32(r + at + 8), nbits = u32(r + at + 12);
	Picture p;
	int up;
	if (!ninfo && !nbits)
	{
		blank(g, q.x, q.y, q.w, q.h, rop);
		return;
	}
	if (rop == 0 || rop == 0xFF || rop == 0xF0)
	{
		blank(g, q.x, q.y, q.w, q.h, rop);
		return;
	}
	if (info > size || ninfo > size - info || bits > size)
		return;
	if (!gdi_dib(r + info, ninfo, r + bits, nbits > size - bits ? size - bits : nbits, &p, &up))
		return;
	if (from_below && up && q.sh > 0)
		q.sy = p.h - q.sy - q.sh;
	gdi_picture(g, &p, q.x, q.y, q.w, q.h, q.sx, q.sy, q.sw, q.sh, (int)rop, opacity, alpha, key);
	gdi_picture_free(&p);
}

static Place place(const u8 *r, size_t dest, size_t src)
{
	Place q;
	q.x = i32(r + dest);
	q.y = i32(r + dest + 4);
	q.w = i32(r + dest + 8);
	q.h = i32(r + dest + 12);
	q.sx = i32(r + src);
	q.sy = i32(r + src + 4);
	q.sw = q.w;
	q.sh = q.h;
	return q;
}

static void gradient(Gdi *g, const u8 *r, size_t size)
{
	size_t nv, nt, i, k, tri;
	unsigned int mode;
	const u8 *v, *t;
	if (size < 36)
		return;
	nv = u32(r + 24);
	nt = u32(r + 28);
	mode = u32(r + 32);
	tri = mode == 2 ? 3 : 2;
	if (mode > 2 || nv > (size - 36) / 16 || nt > (size - 36 - nv * 16) / (4 * tri))
		return;
	v = r + 36;
	t = v + nv * 16;
	for (i = 0; i < nt; i++, t += 4 * tri)
	{
		Pt p[3];
		unsigned int c[3], sum[3] = {0, 0, 0};
		for (k = 0; k < tri; k++)
		{
			const size_t j = u32(t + 4 * k);
			if (j >= nv)
				return;
			p[k] = point(v + 16 * j, 0);
			c[k] = (unsigned int)v[16 * j + 9] << 16 | (unsigned int)v[16 * j + 11] << 8 | v[16 * j + 13];
			sum[0] += c[k] >> 16;
			sum[1] += c[k] >> 8 & 255;
			sum[2] += c[k] & 255;
		}
		if (tri == 2)
			gdi_gradient(g, p, c, mode == 1);
		else
		{
			/* a triangle has one colour, the mean of its corners */
			const Object b = g->s.brush, pn = g->s.pen;
			const Pt at = g->s.at;
			g->s.brush.style = 0;
			g->s.brush.color = sum[0] / 3 << 16 | sum[1] / 3 << 8 | sum[2] / 3;
			g->s.pen.style = 5;
			gdi_begin(g);
			gdi_move(g, p[0]);
			gdi_line(g, p[1]);
			gdi_line(g, p[2]);
			gdi_close(g);
			gdi_end(g, 2);
			g->s.brush = b;
			g->s.pen = pn;
			gdi_move(g, at);
		}
	}
}

/* The rectangles of a region, in *rects (malloc()'d). */
static size_t region(const u8 *p, size_t size, double (**rects)[4])
{
	size_t n, i, k, head;
	*rects = NULL;
	if (size < 32)
		return 0;
	head = u32(p);
	n = u32(p + 8);
	if (head < 32 || head > size || n > (size - head) / 16 || !n)
		return 0;
	*rects = malloc(n * sizeof(**rects));
	for (i = 0; *rects && i < n; i++)
		for (k = 0; k < 4; k++)
			(*rects)[i][k] = i32(p + head + 16 * i + 4 * k);
	return *rects ? n : 0;
}

static void fill_region(Gdi *g, const u8 *r, size_t size, size_t at)
{
	double (*q)[4];
	const size_t n = at < size ? region(r + at, size - at, &q) : 0;
	size_t i;
	if (!n)
		return;
	for (i = 0; i < n; i++)
		gdi_brush_rect(g, q[i][0], q[i][1], q[i][2] - q[i][0], q[i][3] - q[i][1]);
	free(q);
}

static void scale(double *v, const u8 *r)
{
	int i;
	for (i = 0; i < 2; i++)
		if (u32(r + 8 + 8 * i) && u32(r + 12 + 8 * i))
			v[i] = v[i] * i32(r + 8 + 8 * i) / i32(r + 12 + 8 * i);
}

static void record(Emf *e, unsigned int type, const u8 *r, size_t size)
{
	Gdi *g = e->g;
	State *s = &g->s;
	Object *o;
	double m[6];
	Pt a, b;
	int i;
	switch (type)
	{
	case 2: poly(g, r, size, 0, 1, 0, 0); return;
	case 3: poly(g, r, size, 0, 0, 0, 1); return;
	case 4: poly(g, r, size, 0, 0, 0, 0); return;
	case 5: poly(g, r, size, 0, 1, 1, 0); return;
	case 6: poly(g, r, size, 0, 0, 1, 0); return;
	case 7: polypoly(g, r, size, 0, 0); return;
	case 8: polypoly(g, r, size, 0, 1); return;
	case 85: poly(g, r, size, 1, 1, 0, 0); return;
	case 86: poly(g, r, size, 1, 0, 0, 1); return;
	case 87: poly(g, r, size, 1, 0, 0, 0); return;
	case 88: poly(g, r, size, 1, 1, 1, 0); return;
	case 89: poly(g, r, size, 1, 0, 1, 0); return;
	case 90: polypoly(g, r, size, 1, 0); return;
	case 91: polypoly(g, r, size, 1, 1); return;
	case 56: polydraw(g, r, size, 0); return;
	case 92: polydraw(g, r, size, 1); return;
	case 28: return;
	case 59: gdi_begin_path(g); return;
	case 60: gdi_end_path(g); return;
	case 61: gdi_close(g); return;
	case 62: gdi_paint_path(g, 2); return;
	case 63: gdi_paint_path(g, 3); return;
	case 64: gdi_paint_path(g, 1); return;
	case 68: g->in_path = 0; g->path.n = 0; return;
	case 33: gdi_save(g); return;
	case 83: text(g, r, size, 0); return;
	case 84: text(g, r, size, 1); return;
	case 108: small_text(g, r, size); return;
	case 118: gradient(g, r, size); return;
	case 70:
		if (size >= 16 && !memcmp(r + 12, "EMF+", 4))
			e->plus = 1;
		return;
	}
	if (size < 12)
		return;
	switch (type)
	{
	case 17: s->mode = (int)u32(r + 8); if (s->mode < 1 || s->mode > 8) s->mode = 1; return;
	case 18: s->opaque = u32(r + 8) == 2; return;
	case 19: s->winding = u32(r + 8) == 2; return;
	case 20: s->rop = (int)(u32(r + 8) & 31); return;
	case 22: s->align = (int)u32(r + 8); return;
	case 24: s->ink = rgb(r + 8); return;
	case 25: s->paper = rgb(r + 8); return;
	case 34: gdi_restore(g, (int)i32(r + 8)); return;
	case 57: g->clockwise = u32(r + 8) == 2; return;
	case 58: s->miter = f32(r + 8) > 0 && u32(r + 8) > 0x10000 ? f32(r + 8) : i32(r + 8); return;
	case 67: gdi_clip_path(g, (int)u32(r + 8)); return;
	case 37:
		if (u32(r + 8) >> 31)
			gdi_stock(g, u32(r + 8) & 255);
		else if (u32(r + 8) < g->nobj)
			gdi_select(g, &g->obj[u32(r + 8)]);
		return;
	case 40:
		if (u32(r + 8) < g->nobj)
			g->obj[u32(r + 8)].type = OBJ_NONE;
		return;
	}
	if (size < 16)
		return;
	a = point(r + 8, 0);
	switch (type)
	{
	case 9: s->wext[0] = a.x; s->wext[1] = a.y; return;
	case 10: s->worg[0] = a.x; s->worg[1] = a.y; return;
	case 11: s->vext[0] = a.x; s->vext[1] = a.y; return;
	case 12: s->vorg[0] = a.x; s->vorg[1] = a.y; return;
	case 27: gdi_move(g, a); return;
	case 54:
		if (!g->in_path)
			gdi_begin(g);
		gdi_line(g, a);
		gdi_end(g, 1);
		return;
	case 75:
	{
		double (*q)[4];
		size_t n;
		if (u32(r + 8) == 0)
		{
			if (u32(r + 12) == 5)
				gdi_no_clip(g);
			return;
		}
		n = region(r + 16, size - 16, &q);
		if (n <= 20000)
			gdi_clip_rects(g, (const double(*)[4])q, n, (int)u32(r + 12), 0);
		free(q);
		return;
	}
	}
	if (size < 24)
		return;
	b = point(r + 16, 0);
	switch (type)
	{
	case 15: gdi_fill_rect(g, a.x, a.y, 1, 1, rgb(r + 16)); return;
	case 29:
	case 30:
	{
		double q[1][4];
		q[0][0] = a.x; q[0][1] = a.y; q[0][2] = b.x; q[0][3] = b.y;
		gdi_clip_rects(g, (const double(*)[4])q, 1, type == 29 ? 4 : 1, 1);
		return;
	}
	case 31: scale(s->vext, r); return;
	case 32: scale(s->wext, r); return;
	case 42: gdi_arc(g, a.x, a.y, b.x, b.y, a, b, ELLIPSE); return;
	case 43: gdi_rect(g, a.x, a.y, b.x, b.y, 0, 0); return;
	case 39:
	case 93:
	case 94:
	case 95:
	case 38:
	case 82:
		o = gdi_object(g, u32(r + 8));
		if (!o)
			return;
		memset(o, 0, sizeof(*o));
		if (type == 39)
			brush(o, u32(r + 12), r + 16, u32(r + 20));
		else if (type == 38 && size >= 28)
			pen(o, u32(r + 12) & 15, i32(r + 16), r + 24);
		else if (type == 95 && size >= 48)
		{
			const unsigned int style = u32(r + 28);
			pen(o, style, (style & 0xF0000) ? i32(r + 32) : 0, r + 40);
			if (u32(r + 36) == 1)
				o->style = 5;
		}
		else if (type == 82)
			font(o, r + 12, size - 12);
		else if ((type == 93 || type == 94) && size >= 32)
			pattern(g, o, r, size, type == 93);
		return;
	}
	if (size < 32)
		return;
	switch (type)
	{
	case 44: gdi_rect(g, a.x, a.y, b.x, b.y, i32(r + 24), i32(r + 28)); return;
	case 35:
	case 36:
		for (i = 0; i < 6; i++)
			m[i] = f32(r + 8 + 4 * i);
		if (type == 35 || (size >= 36 && u32(r + 32) == 4))
			memcpy(s->world, m, sizeof(m));
		else if (size >= 36 && u32(r + 32) == 1)
		{
			memset(s->world, 0, sizeof(s->world));
			s->world[0] = s->world[3] = 1;
		}
		else if (size >= 36 && u32(r + 32) == 2)
			gdi_transform(s->world, m, s->world);
		else if (size >= 36 && u32(r + 32) == 3)
			gdi_transform(s->world, s->world, m);
		return;
	case 41:
	{
		/* a radius and two angles, in degrees and against the clock */
		const double rad = u32(r + 16), from = f32(r + 20) * 3.14159265358979 / 180, by = f32(r + 24) * 3.14159265358979 / 180;
		Pt p, q;
		const int old = g->clockwise;
		p.x = a.x + rad * cos(from);
		p.y = a.y - rad * sin(from);
		q.x = a.x + rad * cos(from + by);
		q.y = a.y - rad * sin(from + by);
		if (!g->in_path)
			gdi_begin(g);
		g->clockwise = by < 0;
		gdi_arc(g, a.x - rad, a.y - rad, a.x + rad, a.y + rad, p, q, ARC_TO);
		g->clockwise = old;
		gdi_end(g, 1);
		return;
	}
	case 71:
		if (u32(r + 28) < g->nobj || u32(r + 28) >> 31)
		{
			const Object old = s->brush;
			if (u32(r + 28) >> 31)
				gdi_stock(g, u32(r + 28) & 255);
			else
				gdi_select(g, &g->obj[u32(r + 28)]);
			fill_region(g, r, size, 32);
			s->brush = old;
		}
		return;
	case 74: fill_region(g, r, size, 28); return;
	}
	if (size < 40)
		return;
	switch (type)
	{
	case 45: gdi_arc(g, a.x, a.y, b.x, b.y, point(r + 24, 0), point(r + 32, 0), ARC); return;
	case 46: gdi_arc(g, a.x, a.y, b.x, b.y, point(r + 24, 0), point(r + 32, 0), CHORD); return;
	case 47: gdi_arc(g, a.x, a.y, b.x, b.y, point(r + 24, 0), point(r + 32, 0), PIE); return;
	case 55:
		if (!g->in_path)
			gdi_begin(g);
		gdi_arc(g, a.x, a.y, b.x, b.y, point(r + 24, 0), point(r + 32, 0), ARC_TO);
		gdi_end(g, 1);
		return;
	}
	if (size < 76)
		return;
	if (type == 80)
	{
		Place q = place(r, 24, 32);
		q.w = q.sw = i32(r + 40);
		q.h = q.sh = i32(r + 44);
		picture(g, r, size, 48, q, 0xCC, 1, 0, -1, 1);
		return;
	}
	if (size < 80)
		return;
	if (type == 81)
	{
		Place q = place(r, 24, 32);
		q.w = i32(r + 72);
		q.h = i32(r + 76);
		q.sw = i32(r + 40);
		q.sh = i32(r + 44);
		picture(g, r, size, 48, q, r[70], 1, 0, -1, 1);
		return;
	}
	if (size < 100)
		return;
	if (type == 76 || type == 78)
		picture(g, r, size, 84, place(r, 24, 44), r[42], 1, 0, -1, 0);
	else if ((type == 77 || type == 114 || type == 116) && size >= 108)
	{
		Place q = place(r, 24, 44);
		q.sw = i32(r + 100);
		q.sh = i32(r + 104);
		if (type == 77)
			picture(g, r, size, 84, q, r[42], 1, 0, -1, 0);
		else if (type == 114)
			picture(g, r, size, 84, q, 0xCC, r[42] / 255.0, r[43] & 1, -1, 0);
		else
			picture(g, r, size, 84, q, 0xCC, 1, 0, (long)rgb(r + 40), 0);
	}
}

static void play(Emf *e, const u8 *data, size_t size)
{
	size_t at = u32(data + 4);
	while (at + 8 <= size && !e->g->err)
	{
		const unsigned int type = u32(data + at);
		const size_t n = u32(data + at + 4);
		if (n < 8 || n > size - at || (n & 3) || type == 14)
			break;
		record(e, type, data + at, n);
		at += n;
	}
}

int mf_read_emf(Gdi *g, const u8 *data, size_t size, char **svg, size_t *svg_size)
{
	Emf e;
	double x, y, w, h, mmw, mmh, longer;
	int i, err;
	memset(&e, 0, sizeof(e));
	e.g = g;
	if (size < 88 || u32(data + 4) < 88 || u32(data + 4) > size)
		return MF_ERR_BITSTREAM;
	for (i = 0; i < 2; i++)
	{
		e.device[i] = i32(data + 72 + 4 * i);
		e.mm[i] = i32(data + 80 + 4 * i);
		if (e.device[i] > 0 && e.mm[i] > 0)
			g->px[i] = e.device[i] / e.mm[i];
	}
	/* the frame is in hundredths of a millimetre */
	x = i32(data + 24) / 100 * g->px[0];
	y = i32(data + 28) / 100 * g->px[1];
	w = i32(data + 32) / 100 * g->px[0] - x;
	h = i32(data + 36) / 100 * g->px[1] - y;
	if (!(w >= 1) || !(h >= 1))
	{
		x = i32(data + 8);
		y = i32(data + 12);
		w = i32(data + 16) - x + 1;
		h = i32(data + 20) - y + 1;
	}
	if (!(w >= 1) || !(h >= 1))
	{
		/* neither: what the drawing spans, from a first reading */
		const double px[2] = {g->px[0], g->px[1]};
		play(&e, data, size);
		x = g->lo[0];
		y = g->lo[1];
		w = g->hi[0] - x;
		h = g->hi[1] - y;
		gdi_free(g);
		gdi_init(g);
		g->px[0] = px[0];
		g->px[1] = px[1];
		if (!(w > 0) || !(h > 0))
			return e.plus ? MF_ERR_PLUS : MF_ERR_EMPTY;
	}
	else
	{
		/* Enterprise Architect: what is drawn is above the frame, upside down */
		const double top = i32(data + 12), bottom = i32(data + 20);
		g->flip = top < y - h / 2 && bottom < y + h / 2 && -bottom > y - h / 4 && -top < y + h * 1.25;
	}
	if (!g->flip && i32(data + 16) > i32(data + 8) && i32(data + 20) > i32(data + 12))
	{
		/* a frame that leaves out much of the drawing, as those of the icons of
		 * embedded files do: all of it is shown */
		const double r = i32(data + 16) + 1, b = i32(data + 20) + 1, l = i32(data + 8), t = i32(data + 12);
		if (r > x + 1.015 * w && r < x + 3 * w) w = r - x;
		if (b > y + 1.015 * h && b < y + 3 * h) h = b - y;
		if (l < x - 0.015 * w && l > x - 2 * w) { w += x - l; x = l; }
		if (t < y - 0.015 * h && t > y - 2 * h) { h += y - t; y = t; }
	}
	if (w / h > 1000 || h / w > 1000)
		return MF_ERR_EMPTY;
	longer = w > h ? w : h;
	g->k = 2000 / longer;
	play(&e, data, size);
	mmw = w / g->px[0] / 25.4 * 96;
	mmh = h / g->px[1] / 25.4 * 96;
	longer = mmw > mmh ? mmw : mmh;
	if (longer > 2048)
	{
		mmw *= 2048 / longer;
		mmh *= 2048 / longer;
	}
	err = gdi_finish(g, x, y, w, h, mmw, mmh, svg, svg_size);
	return err == MF_ERR_EMPTY && e.plus ? MF_ERR_PLUS : err;
}
