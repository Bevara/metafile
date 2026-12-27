/*
 *  The records of a WMF file - see gdi.h. After [MS-WMF]. The numbers of a record
 *  come last one first.
 */

#include "gdi.h"
#include "metafile.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static unsigned int u16(const u8 *p) { return p[0] | (unsigned int)p[1] << 8; }
static unsigned int u32(const u8 *p) { return u16(p) | u16(p + 2) << 16; }
static double i16(const u8 *p) { return (double)(short)u16(p); }
static unsigned int rgb(const u8 *p) { return (unsigned int)p[0] << 16 | (unsigned int)p[1] << 8 | p[2]; }

static Pt point(const u8 *p)
{
	Pt q;
	q.x = i16(p);
	q.y = i16(p + 2);
	return q;
}

/* Two numbers, Y first. */
static Pt yx(const u8 *p)
{
	Pt q;
	q.x = i16(p + 2);
	q.y = i16(p);
	return q;
}

static void run(Gdi *g, const u8 *p, size_t n, int closed)
{
	const Pt at = g->s.at;
	size_t i;
	if (!n)
		return;
	gdi_move(g, point(p));
	for (i = 1; i < n; i++)
		gdi_line(g, point(p + 4 * i));
	if (closed)
		gdi_close(g);
	gdi_move(g, at);
}

static Object *place_for(Gdi *g)
{
	size_t i;
	Object *o;
	for (i = 0; i < g->nobj && g->obj[i].type != OBJ_NONE; i++)
		;
	o = gdi_object(g, i);
	if (o)
		memset(o, 0, sizeof(*o));
	return o;
}

/* A bitmap in one piece: where its bits are. */
static size_t bits_at(const u8 *p, size_t n)
{
	size_t head, colors = 0, bpp, at;
	if (n < 16)
		return 0;
	head = u32(p);
	if (head == 12)
	{
		bpp = u16(p + 10);
		at = 12 + (bpp <= 8 ? ((size_t)1 << bpp) * 3 : 0);
	}
	else
	{
		if (head < 40 || head > n)
			return 0;
		bpp = u16(p + 14);
		if (bpp <= 8 && bpp)
			colors = (size_t)1 << bpp;
		if (u32(p + 32) && (bpp > 8 || u32(p + 32) < colors) && u32(p + 32) <= 256)
			colors = u32(p + 32);
		at = head + colors * 4 + (u32(p + 16) == 3 && head == 40 ? 12 : 0);
	}
	return at < n ? at : 0;
}

static int bitmap(const u8 *p, size_t n, Picture *q, int *up)
{
	const size_t at = bits_at(p, n);
	return at && gdi_dib(p, at, p + at, n - at, q, up);
}

static void picture(Gdi *g, const u8 *dib, size_t n, Pt to, double w, double h, Pt from, double sw, double sh, unsigned int rop, int from_below)
{
	Picture p;
	int up;
	if (rop == 0 || rop == 0xFF || rop == 0xF0)
	{
		if (rop == 0xF0)
			gdi_brush_rect(g, to.x, to.y, w, h);
		else
			gdi_fill_rect(g, to.x, to.y, w, h, rop ? 0xFFFFFF : 0);
		return;
	}
	if (!bitmap(dib, n, &p, &up))
		return;
	if (from_below && up && sh > 0)
		from.y = p.h - from.y - sh;
	gdi_picture(g, &p, to.x, to.y, w, h, from.x, from.y, sw, sh, (int)rop, 1, 0, -1);
	gdi_picture_free(&p);
}

static void text(Gdi *g, Pt at, const u8 *s, size_t n, const u8 *dx)
{
	unsigned int *c = malloc(n * sizeof(*c) + 1);
	double *d = dx ? malloc(n * sizeof(*d) + 1) : NULL;
	size_t i, k = 0;
	if (!c)
	{
		free(d);
		g->err = 1;
		return;
	}
	for (i = 0; i < n; i++, k++)
	{
		const size_t from = i;
		c[k] = gdi_next(&g->s.font, s, n, &i);
		if (d)
			d[k] = i16(dx + 2 * from) + (i > from ? i16(dx + 2 * i) : 0);
	}
	gdi_text(g, at, c, k, d);
	free(c);
	free(d);
}

/* p: what follows the number of the function, n bytes. */
static void record(Gdi *g, unsigned int f, const u8 *p, size_t n)
{
	static const unsigned char styles[16] = {0, 1, 2, 3, 4, 5, 0, 1, 2};
	State *s = &g->s;
	Object *o;
	size_t i, k, at;
	Pt a;
	if (f == 0x1E)
	{
		gdi_save(g);
		return;
	}
	if (f == 0xF7 || f == 0x6FF || f == 0x1F9)
	{
		/* a palette, a region, a pattern of a device: they take a place */
		o = place_for(g);
		if (o)
		{
			o->type = f == 0x1F9 ? OBJ_BRUSH : OBJ_OTHER;
			o->style = f == 0x1F9 ? 3 : 0;
		}
		return;
	}
	if (n < 2)
		return;
	switch (f)
	{
	case 0x102: s->opaque = u16(p) == 2; return;
	case 0x104: s->rop = (int)(u16(p) & 31); return;
	case 0x106: s->winding = u16(p) == 2; return;
	case 0x108: s->extra = i16(p); return;
	case 0x127: gdi_restore(g, (int)i16(p)); return;
	case 0x12C: if (!u16(p)) gdi_no_clip(g); return;
	case 0x12D: if (u16(p) < g->nobj) gdi_select(g, &g->obj[u16(p)]); return;
	case 0x12E: s->align = (int)u16(p); return;
	case 0x1F0: if (u16(p) < g->nobj) g->obj[u16(p)].type = OBJ_NONE; return;
	case 0x325:
	case 0x324:
		k = u16(p);
		if (k > (n - 2) / 4)
			k = (n - 2) / 4;
		gdi_begin(g);
		run(g, p + 2, k, f == 0x324);
		gdi_end(g, f == 0x324 ? 3 : 1);
		return;
	case 0x538:
		k = u16(p);
		if (k > (n - 2) / 2)
			return;
		at = 2 + 2 * k;
		gdi_begin(g);
		for (i = 0; i < k; i++)
		{
			const size_t c = u16(p + 2 + 2 * i);
			if (c > (n - at) / 4)
				break;
			run(g, p + at, c, 1);
			at += 4 * c;
		}
		gdi_end(g, 3);
		return;
	case 0x521:
		k = u16(p);
		at = 2 + ((k + 1) & ~(size_t)1);
		if (at + 4 <= n)
			text(g, yx(p + at), p + 2, k, NULL);
		return;
	}
	if (n < 4)
		return;
	a = yx(p);
	switch (f)
	{
	case 0x201: s->paper = rgb(p); return;
	case 0x209: s->ink = rgb(p); return;
	case 0x20B: s->worg[0] = a.x; s->worg[1] = a.y; return;
	case 0x20C:
		if (a.x != 0 && a.y != 0)
		{
			s->wext[0] = a.x;
			s->wext[1] = a.y;
		}
		return;
	case 0x20F: s->worg[0] += a.x; s->worg[1] += a.y; return;
	case 0x213:
		gdi_begin(g);
		gdi_line(g, a);
		gdi_end(g, 1);
		return;
	case 0x214: gdi_move(g, a); return;
	case 0x142:
		o = place_for(g);
		if (o)
		{
			Picture q;
			int up;
			o->type = OBJ_BRUSH;
			o->style = 3;
			if (bitmap(p + 4, n - 4, &q, &up))
			{
				o->hatch = gdi_pattern(g, &q);
				gdi_picture_free(&q);
			}
		}
		return;
	}
	if (n < 8)
		return;
	switch (f)
	{
	case 0x2FA:
	case 0x2FC:
	case 0x2FB:
		if (n < 10 && f == 0x2FA)
			return;
		o = place_for(g);
		if (!o)
			return;
		if (f == 0x2FA)
		{
			o->type = OBJ_PEN;
			o->style = styles[p[0] & 15];
			o->cap = p[1] & 15;
			o->join = p[1] >> 4;
			if (o->cap > 2) o->cap = 0;
			if (o->join > 2) o->join = 0;
			o->width = fabs(i16(p + 2));
			o->color = rgb(p + 6);
		}
		else if (f == 0x2FC)
		{
			o->type = OBJ_BRUSH;
			o->style = u16(p) == 1 ? 1 : u16(p) == 2 ? 2 : 0;
			o->color = rgb(p + 2);
			o->hatch = (int)(u16(p + 6) < 6 ? u16(p + 6) : 5);
		}
		else
		{
			char name[33];
			o->type = OBJ_FONT;
			if (n < 18)
				return;
			o->height = i16(p);
			o->wide = i16(p + 2);
			o->turn = i16(p + 4) / 10;
			o->weight = (int)i16(p + 8);
			o->italic = p[10];
			o->underline = p[11];
			o->strike = p[12];
			o->charset = p[13];
			o->family = (p[17] >> 4) == 1 ? 1 : (p[17] >> 4) == 3 || (p[17] & 3) == 1 ? 2 : 0;
			for (i = 0; i < 32 && 18 + i < n; i++)
				name[i] = (char)p[18 + i];
			name[i] = 0;
			gdi_font_name(o, name);
		}
		return;
	case 0x410:
		if (u16(p) && u16(p + 2) && u16(p + 4) && u16(p + 6))
		{
			s->wext[1] = s->wext[1] * i16(p + 2) / i16(p);
			s->wext[0] = s->wext[0] * i16(p + 6) / i16(p + 4);
		}
		return;
	case 0x415:
	case 0x416:
	{
		double q[1][4];
		q[0][0] = i16(p + 6); q[0][1] = i16(p + 4); q[0][2] = i16(p + 2); q[0][3] = i16(p);
		gdi_clip_rects(g, (const double(*)[4])q, 1, f == 0x415 ? 4 : 1, 1);
		return;
	}
	case 0x418: gdi_arc(g, i16(p + 6), i16(p + 4), i16(p + 2), i16(p), a, a, ELLIPSE); return;
	case 0x41B: gdi_rect(g, i16(p + 6), i16(p + 4), i16(p + 2), i16(p), 0, 0); return;
	case 0x41F: gdi_fill_rect(g, i16(p + 6), i16(p + 4), 1, 1, rgb(p)); return;
	case 0xA32:
	{
		const unsigned int opt = u16(p + 6);
		const int clip = s->clip;
		double q[1][4];
		k = u16(p + 4);
		at = 8;
		if (opt & 6)
		{
			if (n < 16)
				return;
			for (i = 0; i < 4; i++)
				q[0][i] = i16(p + 8 + 2 * i);
			at = 16;
			if (opt & 2)
				gdi_fill_rect(g, q[0][0], q[0][1], q[0][2] - q[0][0], q[0][3] - q[0][1], s->paper);
			if (opt & 4)
				gdi_clip_rects(g, (const double(*)[4])q, 1, 1, 1);
		}
		if (k && k <= n - at)
		{
			const size_t dx = at + ((k + 1) & ~(size_t)1);
			text(g, a, p + at, k, dx + 2 * k <= n ? p + dx : NULL);
		}
		s->clip = clip;
		return;
	}
	}
	if (n < 12)
		return;
	switch (f)
	{
	case 0x61C: gdi_rect(g, i16(p + 10), i16(p + 8), i16(p + 6), i16(p + 4), i16(p + 2), i16(p)); return;
	case 0x61D: picture(g, NULL, 0, yx(p + 8), i16(p + 6), i16(p + 4), a, 0, 0, p[2] == 0xF0 || !p[2] || p[2] == 0xFF ? p[2] : 0xAA, 0); return;
	}
	if (n < 16)
		return;
	switch (f)
	{
	case 0x817: gdi_arc(g, i16(p + 14), i16(p + 12), i16(p + 10), i16(p + 8), yx(p + 4), a, ARC); return;
	case 0x81A: gdi_arc(g, i16(p + 14), i16(p + 12), i16(p + 10), i16(p + 8), yx(p + 4), a, PIE); return;
	case 0x830: gdi_arc(g, i16(p + 14), i16(p + 12), i16(p + 10), i16(p + 8), yx(p + 4), a, CHORD); return;
	case 0x940:
		if (n == 18)
			picture(g, NULL, 0, yx(p + 14), i16(p + 12), i16(p + 10), a, 0, 0, p[2], 0);
		else
			picture(g, p + 16, n - 16, yx(p + 12), i16(p + 10), i16(p + 8), yx(p + 4), i16(p + 10), i16(p + 8), p[2], 0);
		return;
	}
	if (n < 22)
		return;
	if (f == 0xB41)
		picture(g, p + 20, n - 20, yx(p + 16), i16(p + 14), i16(p + 12), yx(p + 8), i16(p + 6), i16(p + 4), p[2], 0);
	else if (f == 0xD33)
		picture(g, p + 18, n - 18, yx(p + 14), i16(p + 12), i16(p + 10), yx(p + 6), i16(p + 12), i16(p + 10), 0xCC, 1);
	else if (f == 0xF43)
		picture(g, p + 22, n - 22, yx(p + 18), i16(p + 16), i16(p + 14), yx(p + 10), i16(p + 8), i16(p + 6), p[2], 1);
}

/* window: only looks for the first size of the window. */
static int play(Gdi *g, const u8 *data, size_t size, double *window)
{
	size_t at = 18;
	while (at + 6 <= size && !g->err)
	{
		const size_t words = u32(data + at);
		const unsigned int f = u16(data + at + 4);
		if (words < 3 || words > (size - at) / 2)
			break;
		if (!f)
			break;
		if (!window)
			record(g, f, data + at + 6, words * 2 - 6);
		else if (f == 0x20C && words >= 5 && u16(data + at + 6) && u16(data + at + 8))
		{
			window[0] = i16(data + at + 8);
			window[1] = i16(data + at + 6);
			return 1;
		}
		at += words * 2;
	}
	return 0;
}

int mf_read_wmf(Gdi *g, const u8 *data, size_t size, char **svg, size_t *svg_size)
{
	double org[2] = {0, 0}, ext[2] = {0, 0}, w, h, inch = 0, longer, first[2];
	int k, known;
	if (size >= 40 && u32(data) == 0x9AC6CDD7u)
	{
		org[0] = i16(data + 6);
		org[1] = i16(data + 8);
		ext[0] = i16(data + 10) - org[0];
		ext[1] = i16(data + 12) - org[1];
		inch = u16(data + 14);
		data += 22;
		size -= 22;
	}
	if (size < 24 || (u16(data) != 1 && u16(data) != 2) || u16(data + 2) != 9)
		return MF_ERR_BITSTREAM;
	known = ext[0] != 0 && ext[1] != 0;
	if (!known)
	{
		inch = 0;
		org[0] = org[1] = 0;
		known = play(g, data, size, first);
		ext[0] = known ? first[0] : 0;
		ext[1] = known ? first[1] : 0;
	}
	if (!known)
	{
		/* no window: what the drawing spans, from a first reading */
		play(g, data, size, NULL);
		for (k = 0; k < 2; k++)
		{
			org[k] = g->lo[k];
			ext[k] = g->hi[k] - g->lo[k];
		}
		gdi_free(g);
		gdi_init(g);
		if (!(ext[0] > 0) || !(ext[1] > 0))
			return MF_ERR_EMPTY;
	}
	w = fabs(ext[0]);
	h = fabs(ext[1]);
	if (w / h > 1000 || h / w > 1000)
		return MF_ERR_EMPTY;
	longer = w > h ? w : h;
	g->k = 1;
	g->s.mode = 8;
	for (k = 0; k < 2; k++)
	{
		g->s.worg[k] = org[k];
		g->s.wext[k] = ext[k];
	}
	g->s.vext[0] = w * 2000 / longer;
	g->s.vext[1] = h * 2000 / longer;
	g->px[0] = g->px[1] = inch > 0 ? inch / 25.4 * 2000 / longer : 2000 / 270.0;
	w = g->s.vext[0];
	h = g->s.vext[1];
	play(g, data, size, NULL);
	longer = inch > 0 ? longer / inch * 96 : 1024;
	if (longer > 2048)
		longer = 2048;
	return gdi_finish(g, 0, 0, w, h, w * longer / 2000, h * longer / 2000, svg, svg_size);
}
