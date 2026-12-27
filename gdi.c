/*
 *  What the records of WMF and EMF files ask of Windows' GDI, written as SVG - see
 *  gdi.h.
 */

#include "gdi.h"
#include "charsets.h"
#include "signs.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define MF_OK          0
#define MF_ERR_MEMORY -1
#define MF_ERR_EMPTY  -4

#define PI 3.14159265358979323846
/* the longer side of the drawing, in the units of its SVG */
#define SIDE 2000.0
/* and the thinnest line in it */
#define THIN 1.6
#define MAX_OBJECTS 65536

/* ---- text ---- */

static void put(Gdi *g, Text *t, const char *s, size_t n)
{
	if (g->err)
		return;
	if (n > t->cap - t->n)
	{
		const size_t cap = (t->n + n) * 2 + 256;
		char *more = realloc(t->s, cap);
		if (!more)
		{
			g->err = 1;
			return;
		}
		t->s = more;
		t->cap = cap;
	}
	memcpy(t->s + t->n, s, n);
	t->n += n;
}

static void str(Gdi *g, Text *t, const char *s) { put(g, t, s, strlen(s)); }

static void whole(Gdi *g, Text *t, long v)
{
	char b[24];
	int i = sizeof(b), neg = v < 0;
	unsigned long u = neg ? 0ul - (unsigned long)v : (unsigned long)v;
	do
		b[--i] = (char)('0' + u % 10);
	while (u /= 10);
	if (neg)
		b[--i] = '-';
	put(g, t, b + i, sizeof(b) - (size_t)i);
}

/* Two digits after the point, or six for the small ones. */
static void num(Gdi *g, Text *t, double v)
{
	const int small = fabs(v) < 0.1;
	long n;
	char b[8];
	int i, k = small ? 6 : 2;
	if (!(fabs(v) < 1e7))
		v = v > 0 ? 1e7 : v < 0 ? -1e7 : 0;
	if (v < 0)
	{
		str(g, t, "-");
		v = -v;
	}
	n = (long)(v * (small ? 1e6 : 100) + 0.5);
	whole(g, t, n / (small ? 1000000 : 100));
	n %= small ? 1000000 : 100;
	if (!n)
		return;
	b[0] = '.';
	for (i = k; i; i--, n /= 10)
		b[i] = (char)('0' + n % 10);
	while (b[k] == '0')
		k--;
	put(g, t, b, (size_t)k + 1);
}

static void attr(Gdi *g, Text *t, const char *name, double v)
{
	str(g, t, " ");
	str(g, t, name);
	str(g, t, "=\"");
	num(g, t, v);
	str(g, t, "\"");
}

static void color(Gdi *g, Text *t, unsigned int c)
{
	static const char hex[] = "0123456789abcdef";
	char b[7];
	int i;
	b[0] = '#';
	for (i = 0; i < 6; i++)
		b[1 + i] = hex[c >> (20 - 4 * i) & 15];
	put(g, t, b, 7);
}

static void append(Gdi *g, Text *t, const Text *from)
{
	if (from->n)
		put(g, t, from->s, from->n);
}

/* ---- places ---- */

void gdi_transform(double *r, const double *a, const double *b)
{
	double t[6];
	t[0] = a[0] * b[0] + a[1] * b[2];
	t[1] = a[0] * b[1] + a[1] * b[3];
	t[2] = a[2] * b[0] + a[3] * b[2];
	t[3] = a[2] * b[1] + a[3] * b[3];
	t[4] = a[4] * b[0] + a[5] * b[2] + b[4];
	t[5] = a[4] * b[1] + a[5] * b[3] + b[5];
	memcpy(r, t, sizeof(t));
}

/* From the page to the device. */
static void page(const Gdi *g, double *m)
{
	static const double unit[6] = {1, 0.1, 0.01, 0.254, 0.0254, 25.4 / 1440};
	const State *s = &g->s;
	double sx = 1, sy = 1;
	if (s->mode >= 2 && s->mode <= 6)
	{
		sx = g->px[0] * unit[s->mode - 1];
		sy = -g->px[1] * unit[s->mode - 1];
	}
	else if (s->mode >= 7)
	{
		sx = s->wext[0] != 0 ? s->vext[0] / s->wext[0] : 1;
		sy = s->wext[1] != 0 ? s->vext[1] / s->wext[1] : 1;
		if (s->mode == 7)
		{
			/* the same both ways: the smaller one */
			const double a = fabs(sx) / g->px[0], b = fabs(sy) / g->px[1], c = a < b ? a : b;
			if (a > 0 && b > 0)
			{
				sx *= c / a;
				sy *= c / b;
			}
		}
	}
	m[0] = sx;
	m[1] = m[2] = 0;
	m[3] = sy;
	m[4] = s->vorg[0] - s->worg[0] * sx;
	m[5] = s->vorg[1] - s->worg[1] * sy;
	if (g->flip)
	{
		m[3] = -m[3];
		m[5] = -m[5];
	}
}

/* From what the records say to the units of the SVG. */
static void matrix(const Gdi *g, double *m)
{
	double p[6];
	int i;
	page(g, p);
	gdi_transform(m, g->s.world, p);
	for (i = 0; i < 6; i++)
		m[i] *= g->k;
}

static Pt apply(const double *m, Pt p)
{
	Pt q;
	q.x = m[0] * p.x + m[2] * p.y + m[4];
	q.y = m[1] * p.x + m[3] * p.y + m[5];
	return q;
}

static double scale_of(const double *m) { return sqrt(fabs(m[0] * m[3] - m[1] * m[2])); }

static void seen(Gdi *g, Pt q)
{
	const double v[2] = {q.x / g->k, q.y / g->k};
	int i;
	for (i = 0; i < 2; i++)
		if (fabs(v[i]) < 1e6)
		{
			if (v[i] < g->lo[i]) g->lo[i] = v[i];
			if (v[i] > g->hi[i]) g->hi[i] = v[i];
		}
}

static void point(Gdi *g, Text *t, const double *m, Pt p)
{
	const Pt q = apply(m, p);
	seen(g, q);
	num(g, t, q.x);
	str(g, t, " ");
	num(g, t, q.y);
}

/* ---- state ---- */

int gdi_init(Gdi *g)
{
	memset(g, 0, sizeof(*g));
	g->s.world[0] = g->s.world[3] = 1;
	g->s.wext[0] = g->s.wext[1] = g->s.vext[0] = g->s.vext[1] = 1;
	g->s.mode = 1;
	g->s.paper = 0xFFFFFF;
	g->s.opaque = 1;
	g->s.rop = 13;
	g->s.miter = 10;
	g->px[0] = g->px[1] = 96 / 25.4;
	g->k = 1;
	g->lo[0] = g->lo[1] = 1e9;
	g->hi[0] = g->hi[1] = -1e9;
	gdi_stock(g, 0);
	gdi_stock(g, 7);
	gdi_stock(g, 13);
	return MF_OK;
}

void gdi_free(Gdi *g)
{
	free(g->body.s);
	free(g->defs.s);
	free(g->path.s);
	free(g->saved);
	free(g->obj);
	memset(g, 0, sizeof(*g));
}

Object *gdi_object(Gdi *g, size_t i)
{
	if (i >= MAX_OBJECTS)
		return NULL;
	if (i >= g->nobj)
	{
		const size_t n = i * 2 + 32;
		Object *more = realloc(g->obj, n * sizeof(Object));
		if (!more)
		{
			g->err = 1;
			return NULL;
		}
		memset(more + g->nobj, 0, (n - g->nobj) * sizeof(Object));
		g->obj = more;
		g->nobj = n;
	}
	return &g->obj[i];
}

void gdi_select(Gdi *g, const Object *o)
{
	if (o->type == OBJ_PEN)
		g->s.pen = *o;
	else if (o->type == OBJ_BRUSH)
		g->s.brush = *o;
	else if (o->type == OBJ_FONT)
		g->s.font = *o;
}

void gdi_stock(Gdi *g, unsigned int i)
{
	static const unsigned int grey[5] = {0xFFFFFF, 0xC0C0C0, 0x808080, 0x404040, 0};
	Object o;
	memset(&o, 0, sizeof(o));
	if (i <= 5 || i == 18)
	{
		o.type = OBJ_BRUSH;
		o.color = i < 5 ? grey[i] : 0xFFFFFF;
		o.style = i == 5;
	}
	else if (i <= 8 || i == 19)
	{
		o.type = OBJ_PEN;
		o.color = i == 6 ? 0xFFFFFF : 0;
		o.style = i == 8 ? 5 : 0;
	}
	else if (i >= 10 && i <= 17 && i != 15)
	{
		o.type = OBJ_FONT;
		o.weight = 400;
		o.height = 0;
		o.family = i == 10 || i == 11 || i == 16 ? 2 : 0;
	}
	gdi_select(g, &o);
}

void gdi_save(Gdi *g)
{
	State *more;
	if (g->nsaved >= 4096)
		return;
	more = realloc(g->saved, (g->nsaved + 1) * sizeof(State));
	if (!more)
	{
		g->err = 1;
		return;
	}
	g->saved = more;
	g->saved[g->nsaved++] = g->s;
}

/* below zero: from the last one; else its number, from 1 */
void gdi_restore(Gdi *g, int which)
{
	const long i = which < 0 ? (long)g->nsaved + which : (long)which - 1;
	if (i < 0 || i >= (long)g->nsaved)
		return;
	g->s = g->saved[i];
	g->nsaved = (size_t)i;
}

static int has(const char *s, const char *w)
{
	const size_t n = strlen(w);
	size_t i;
	for (; *s; s++)
	{
		for (i = 0; i < n && s[i] && (s[i] | 32) == (w[i] | 32); i++)
			;
		if (i == n)
			return 1;
	}
	return 0;
}

void gdi_font_name(Object *f, const char *name)
{
	static const char *const fixed[] = {"courier", "consol", "mono", "terminal", "fixed", "typewriter", "lucida con"};
	static const char *const serif[] = {"times", "roman", "georgia", "garamond", "cambria", "palatino", "bookman", "century", "serif", "book antiqua", "minion", "math"};
	static const char *const others[] = {"wingdings", "webdings", "marlett", "dingbat", "mt extra"};
	size_t i;
	for (i = 0; i < sizeof(serif) / sizeof(*serif); i++)
		if (has(name, serif[i]))
			f->family = 1;
	if (has(name, "sans"))
		f->family = 0;
	for (i = 0; i < sizeof(fixed) / sizeof(*fixed); i++)
		if (has(name, fixed[i]))
			f->family = 2;
	if (has(name, "symbol") && !has(name, "segoe"))
	{
		f->symbol = 1;
		f->family = 1;
	}
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (has(name, others[i]))
			f->symbol = 2;
}

/* ---- shapes ---- */

static void open_clip(Gdi *g)
{
	if (g->s.clip)
	{
		str(g, &g->body, "<g clip-path=\"url(#c");
		whole(g, &g->body, g->s.clip);
		str(g, &g->body, ")\">");
	}
}

static void close_clip(Gdi *g) { str(g, &g->body, g->s.clip ? "</g>\n" : "\n"); }

static void stroke(Gdi *g)
{
	static const char *const caps[] = {"round", "square", "butt"}, *const joins[] = {"round", "bevel", "miter"};
	static const signed char dashes[5][7] = {{0}, {6, 3, 0}, {2, 2, 0}, {6, 3, 2, 3, 0}, {6, 3, 2, 3, 2, 3, 0}};
	const Object *p = &g->s.pen;
	Text *t = &g->body;
	double m[6], w;
	int i;
	if (p->style == 5)
	{
		str(g, t, " stroke=\"none\"");
		return;
	}
	matrix(g, m);
	w = p->width * scale_of(m);
	if (!(w > THIN))
		w = THIN;
	str(g, t, " stroke=\"");
	color(g, t, g->s.rop == 1 ? 0 : g->s.rop == 16 ? 0xFFFFFF : p->color);
	str(g, t, "\"");
	attr(g, t, "stroke-width", w);
	if (p->cap != 2)
	{
		str(g, t, " stroke-linecap=\"");
		str(g, t, caps[p->cap]);
		str(g, t, "\"");
	}
	if (p->join != 2)
	{
		str(g, t, " stroke-linejoin=\"");
		str(g, t, joins[p->join]);
		str(g, t, "\"");
	}
	else if (g->s.miter != 4)
		attr(g, t, "stroke-miterlimit", g->s.miter >= 1 ? g->s.miter : 1);
	if (p->style >= 1 && p->style <= 4)
	{
		str(g, t, " stroke-dasharray=\"");
		for (i = 0; dashes[p->style][i]; i++)
		{
			if (i)
				str(g, t, " ");
			num(g, t, dashes[p->style][i] * (w > 2 * THIN ? w / 1.5 : 2 * THIN));
		}
		str(g, t, "\"");
	}
}

static void hatch(Gdi *g, int id, const Object *b)
{
	static const char *const lines[6] = {"M-4 8H20", "M8 -4V20", "M-1 -1L17 17", "M-1 17L17 -1", "M-4 8H20M8 -4V20", "M-1 -1L17 17M-1 17L17 -1"};
	Text *t = &g->defs;
	str(g, t, "<pattern id=\"p");
	whole(g, t, id);
	str(g, t, "\" width=\"16\" height=\"16\" patternUnits=\"userSpaceOnUse\">");
	if (g->s.opaque)
	{
		str(g, t, "<rect width=\"16\" height=\"16\" fill=\"");
		color(g, t, g->s.paper);
		str(g, t, "\"/>");
	}
	str(g, t, "<path d=\"");
	str(g, t, lines[b->hatch >= 0 && b->hatch < 6 ? b->hatch : 5]);
	str(g, t, "\" stroke-width=\"2\" stroke=\"");
	color(g, t, b->color);
	str(g, t, "\"/></pattern>\n");
}

static void fill(Gdi *g, int even)
{
	const Object *b = &g->s.brush;
	Text *t = &g->body;
	int id = 0;
	if (b->style == 1)
	{
		str(g, t, " fill=\"none\"");
		return;
	}
	if (b->style == 2)
		hatch(g, id = ++g->ids, b);
	else if (b->style == 3)
		id = b->hatch;
	str(g, t, " fill=\"");
	if (b->style == 2 || (b->style == 3 && id))
	{
		str(g, t, "url(#p");
		whole(g, t, id);
		str(g, t, ")");
	}
	else
		color(g, t, g->s.rop == 1 ? 0 : g->s.rop == 16 ? 0xFFFFFF : b->style == 3 ? 0x808080 : b->color);
	str(g, t, "\"");
	if (even)
		str(g, t, " fill-rule=\"evenodd\"");
}

static void paint(Gdi *g, const Text *shape, int how)
{
	const int line = (how & 1) && g->s.pen.style != 5, inside = (how & 2) && g->s.brush.style != 1;
	if (!shape->n || g->s.rop == 11 || (!line && !inside))
		return;
	open_clip(g);
	str(g, &g->body, "<path");
	if (inside)
		fill(g, !g->s.winding);
	else
		str(g, &g->body, " fill=\"none\"");
	if (line)
		stroke(g);
	str(g, &g->body, " d=\"");
	append(g, &g->body, shape);
	str(g, &g->body, "\"/>");
	close_clip(g);
	g->drawn++;
}

/* The path in the making is also what a shape alone is written in. */
void gdi_begin(Gdi *g)
{
	if (!g->in_path)
		g->path.n = 0;
	g->path_open = 0;
}

void gdi_end(Gdi *g, int how)
{
	if (g->in_path)
		return;
	paint(g, &g->path, how);
	g->path.n = 0;
	g->path_open = 0;
}

void gdi_move(Gdi *g, Pt p)
{
	g->s.at = p;
	g->path_open = 0;
}

static void figure(Gdi *g, const double *m)
{
	if (g->path_open)
		return;
	str(g, &g->path, "M");
	point(g, &g->path, m, g->s.at);
	g->start = g->s.at;
	g->path_open = 1;
}

void gdi_line(Gdi *g, Pt p)
{
	double m[6];
	matrix(g, m);
	figure(g, m);
	str(g, &g->path, "L");
	point(g, &g->path, m, p);
	g->s.at = p;
}

void gdi_bezier(Gdi *g, const Pt *p)
{
	double m[6];
	int i;
	matrix(g, m);
	figure(g, m);
	str(g, &g->path, "C");
	for (i = 0; i < 3; i++)
	{
		if (i)
			str(g, &g->path, " ");
		point(g, &g->path, m, p[i]);
	}
	g->s.at = p[2];
}

void gdi_close(Gdi *g)
{
	if (g->path_open)
	{
		str(g, &g->path, "Z");
		g->s.at = g->start;
	}
	g->path_open = 0;
}

static Pt pt(double x, double y)
{
	Pt p;
	p.x = x;
	p.y = y;
	return p;
}

/* A part of an ellipse, from an angle to another, in curves of a quarter at most. */
static void sweep(Gdi *g, double cx, double cy, double rx, double ry, double a, double by)
{
	const int n = (int)ceil(fabs(by) / (PI / 2) - 1e-9);
	const double d = n ? by / n : 0, h = 4.0 / 3 * tan(d / 4);
	int i;
	for (i = 0; i < n; i++, a += d)
	{
		Pt p[3];
		p[0] = pt(cx + rx * (cos(a) - h * sin(a)), cy + ry * (sin(a) + h * cos(a)));
		p[1] = pt(cx + rx * (cos(a + d) + h * sin(a + d)), cy + ry * (sin(a + d) - h * cos(a + d)));
		p[2] = pt(cx + rx * cos(a + d), cy + ry * sin(a + d));
		gdi_bezier(g, p);
	}
}

void gdi_arc(Gdi *g, double l, double t, double r, double b, Pt from, Pt to, Arc kind)
{
	const double cx = (l + r) / 2, cy = (t + b) / 2, rx = fabs(r - l) / 2, ry = fabs(b - t) / 2;
	const Pt at = g->s.at;
	double m[6], a = 0, z = 0, by;
	if (!(rx > 0) || !(ry > 0))
		return;
	if (kind == ELLIPSE)
	{
		gdi_begin(g);
		gdi_move(g, pt(cx + rx, cy));
		sweep(g, cx, cy, rx, ry, 0, 2 * PI);
		gdi_close(g);
		gdi_end(g, 3);
		gdi_move(g, at);
		return;
	}
	if (from.x != cx || from.y != cy)
		a = atan2((from.y - cy) / ry, (from.x - cx) / rx);
	if (to.x != cx || to.y != cy)
		z = atan2((to.y - cy) / ry, (to.x - cx) / rx);
	/* against the clock on the screen, whose Y goes down */
	matrix(g, m);
	by = z - a;
	if ((m[0] * m[3] - m[1] * m[2] > 0) != g->clockwise)
	{
		while (by >= -1e-9) by -= 2 * PI;
		while (by < -2 * PI - 1e-9) by += 2 * PI;
	}
	else
	{
		while (by <= 1e-9) by += 2 * PI;
		while (by > 2 * PI + 1e-9) by -= 2 * PI;
	}
	if (kind != ARC_TO)
		gdi_begin(g);
	if (kind == PIE)
	{
		gdi_move(g, pt(cx, cy));
		gdi_line(g, pt(cx + rx * cos(a), cy + ry * sin(a)));
	}
	else if (kind == ARC_TO)
		gdi_line(g, pt(cx + rx * cos(a), cy + ry * sin(a)));
	else
		gdi_move(g, pt(cx + rx * cos(a), cy + ry * sin(a)));
	sweep(g, cx, cy, rx, ry, a, by);
	if (kind == ARC_TO)
		return;
	if (kind != ARC)
		gdi_close(g);
	gdi_end(g, kind == ARC ? 1 : 3);
	gdi_move(g, at);
}

void gdi_rect(Gdi *g, double l, double t, double r, double b, double w, double h)
{
	const Pt at = g->s.at;
	double v;
	if (r < l) { v = l; l = r; r = v; }
	if (b < t) { v = t; t = b; b = v; }
	w = fabs(w) / 2;
	h = fabs(h) / 2;
	if (w > (r - l) / 2) w = (r - l) / 2;
	if (h > (b - t) / 2) h = (b - t) / 2;
	gdi_begin(g);
	if (!(w > 0) || !(h > 0))
	{
		gdi_move(g, pt(l, t));
		gdi_line(g, pt(r, t));
		gdi_line(g, pt(r, b));
		gdi_line(g, pt(l, b));
	}
	else
	{
		gdi_move(g, pt(l + w, t));
		gdi_line(g, pt(r - w, t));
		sweep(g, r - w, t + h, w, h, -PI / 2, PI / 2);
		gdi_line(g, pt(r, b - h));
		sweep(g, r - w, b - h, w, h, 0, PI / 2);
		gdi_line(g, pt(l + w, b));
		sweep(g, l + w, b - h, w, h, PI / 2, PI / 2);
		gdi_line(g, pt(l, t + h));
		sweep(g, l + w, t + h, w, h, PI, PI / 2);
	}
	gdi_close(g);
	gdi_end(g, 3);
	gdi_move(g, at);
}

/* ---- paths and clips ---- */

void gdi_begin_path(Gdi *g)
{
	g->path.n = 0;
	g->in_path = 1;
	g->path_open = 0;
}

void gdi_end_path(Gdi *g)
{
	g->in_path = 0;
	g->path_open = 0;
}

void gdi_paint_path(Gdi *g, int how)
{
	g->in_path = 0;
	paint(g, &g->path, how);
	g->path.n = 0;
}

static void clip(Gdi *g, const Text *shape, int how, int even)
{
	Text *t = &g->defs;
	const int id = ++g->ids;
	/* or, xor: not known without computing the regions */
	if (how == 2 || how == 3)
		return;
	str(g, t, "<clipPath id=\"c");
	whole(g, t, id);
	str(g, t, "\"");
	if (how != 5 && g->s.clip)
	{
		str(g, t, " clip-path=\"url(#c");
		whole(g, t, g->s.clip);
		str(g, t, ")\"");
	}
	str(g, t, "><path d=\"");
	if (how == 4)
		str(g, t, "M-1e5 -1e5H1e5V1e5H-1e5Z");
	append(g, t, shape);
	str(g, t, even || how == 4 ? "\" clip-rule=\"evenodd\"/></clipPath>\n" : "\"/></clipPath>\n");
	g->s.clip = id;
}

void gdi_clip_path(Gdi *g, int how)
{
	g->in_path = 0;
	if (g->path.n)
		clip(g, &g->path, how, !g->s.winding);
	g->path.n = 0;
}

void gdi_clip_rects(Gdi *g, const double (*r)[4], size_t n, int how, int logical)
{
	const double lo[2] = {g->lo[0], g->lo[1]}, hi[2] = {g->hi[0], g->hi[1]};
	double m[6];
	Text t;
	size_t i;
	memset(&t, 0, sizeof(t));
	matrix(g, m);
	if (!logical)
	{
		memset(m, 0, sizeof(m));
		m[0] = m[3] = g->k;
	}
	for (i = 0; i < n; i++)
	{
		str(g, &t, "M");
		point(g, &t, m, pt(r[i][0], r[i][1]));
		str(g, &t, "L");
		point(g, &t, m, pt(r[i][2], r[i][1]));
		str(g, &t, "L");
		point(g, &t, m, pt(r[i][2], r[i][3]));
		str(g, &t, "L");
		point(g, &t, m, pt(r[i][0], r[i][3]));
		str(g, &t, "Z");
	}
	clip(g, &t, how, 0);
	free(t.s);
	memcpy(g->lo, lo, sizeof(lo));
	memcpy(g->hi, hi, sizeof(hi));
}

void gdi_no_clip(Gdi *g) { g->s.clip = 0; }

/* ---- rectangles without a line ---- */

static void area(Gdi *g, double x, double y, double w, double h)
{
	const Pt at = g->s.at;
	const int in = g->in_path, open = g->path_open;
	const Text path = g->path;
	const Object pen = g->s.pen;
	memset(&g->path, 0, sizeof(g->path));
	g->in_path = 0;
	g->s.pen.style = 5;
	gdi_rect(g, x, y, x + w, y + h, 0, 0);
	free(g->path.s);
	g->path = path;
	g->in_path = in;
	g->path_open = open;
	g->s.pen = pen;
	g->s.at = at;
}

void gdi_fill_rect(Gdi *g, double x, double y, double w, double h, unsigned int c)
{
	const Object b = g->s.brush;
	memset(&g->s.brush, 0, sizeof(b));
	g->s.brush.type = OBJ_BRUSH;
	g->s.brush.color = c;
	area(g, x, y, w, h);
	g->s.brush = b;
}

void gdi_brush_rect(Gdi *g, double x, double y, double w, double h) { area(g, x, y, w, h); }

void gdi_gradient(Gdi *g, const Pt *p, const unsigned int *c, int vertical)
{
	double m[6];
	Pt a, b;
	const Object old = g->s.brush;
	const int id = ++g->ids;
	Text *t = &g->defs;
	matrix(g, m);
	a = apply(m, p[0]);
	b = apply(m, vertical ? pt(p[0].x, p[1].y) : pt(p[1].x, p[0].y));
	str(g, t, "<linearGradient id=\"p");
	whole(g, t, id);
	str(g, t, "\" gradientUnits=\"userSpaceOnUse\"");
	attr(g, t, "x1", a.x);
	attr(g, t, "y1", a.y);
	attr(g, t, "x2", b.x);
	attr(g, t, "y2", b.y);
	str(g, t, "><stop stop-color=\"");
	color(g, t, c[0]);
	str(g, t, "\"/><stop offset=\"1\" stop-color=\"");
	color(g, t, c[1]);
	str(g, t, "\"/></linearGradient>\n");
	g->s.brush.style = 3;
	g->s.brush.hatch = id;
	area(g, p[0].x, p[0].y, p[1].x - p[0].x, p[1].y - p[0].y);
	g->s.brush = old;
}

/* ---- text ---- */

unsigned int gdi_char(const Object *f, unsigned int c)
{
	const unsigned short *set = latin;
	if (f->symbol == 2)
		return 0xE000 + (c & 255);
	if (f->symbol == 1 || f->charset == 2)
		return symbol[c & 255];
	if (c < 128)
		return c;
	switch (f->charset)
	{
	case 238: set = central; break;
	case 204: set = cyrillic; break;
	case 161: set = greek; break;
	case 162: set = turkish; break;
	case 186: set = baltic; break;
	}
	return set[c & 127];
}

unsigned int gdi_next(const Object *f, const u8 *s, size_t n, size_t *i)
{
	const unsigned int c = s[*i];
	unsigned int d;
	if (f->symbol || (f->charset != 128 && f->charset != 129 && f->charset != 134 && f->charset != 136) || c < 0x80)
		return gdi_char(f, c);
	/* Japanese, Korean, Chinese: no font here has these characters, but the wide
	 * figures and letters of Japanese are drawn as the usual ones */
	if (c == 0x80 || (f->charset == 128 && c >= 0xA0 && c < 0xE0) || *i + 1 >= n)
		return 0xFFFD;
	d = s[++*i];
	if (f->charset == 128 && c == 0x82)
	{
		if (d >= 0x4F && d <= 0x58) return '0' + d - 0x4F;
		if (d >= 0x60 && d <= 0x79) return 'A' + d - 0x60;
		if (d >= 0x81 && d <= 0x9A) return 'a' + d - 0x81;
	}
	return 0xFFFD;
}

static void letter(Gdi *g, Text *t, unsigned int c)
{
	char b[4];
	if (c == '&')
		str(g, t, "&amp;");
	else if (c == '<')
		str(g, t, "&lt;");
	else if (c < 128)
	{
		b[0] = (char)c;
		put(g, t, b, 1);
	}
	else if (c < 0x800)
	{
		b[0] = (char)(0xC0 | c >> 6);
		b[1] = (char)(0x80 | (c & 63));
		put(g, t, b, 2);
	}
	else if (c < 0x10000)
	{
		b[0] = (char)(0xE0 | c >> 12);
		b[1] = (char)(0x80 | (c >> 6 & 63));
		b[2] = (char)(0x80 | (c & 63));
		put(g, t, b, 3);
	}
	else
	{
		b[0] = (char)(0xF0 | c >> 18);
		b[1] = (char)(0x80 | (c >> 12 & 63));
		b[2] = (char)(0x80 | (c >> 6 & 63));
		b[3] = (char)(0x80 | (c & 63));
		put(g, t, b, 4);
	}
}

static int sign(unsigned int c)
{
	int i;
	for (i = 0; c >= signs[0].code && i < (int)(sizeof(signs) / sizeof(*signs)); i++)
		if (signs[i].code == c)
			return i;
	return -1;
}

/* About what a character takes, for a font of size 1. */
static double advance(unsigned int c, int family)
{
	const int k = sign(c);
	if (k >= 0)
		return signs[k].wide / 100.0;
	if (family == 2)
		return 0.6;
	if (c == ' ' || (c < 128 && strchr("iljtfI.,:;'!|()[]", (int)c)))
		return 0.28;
	return c == 'm' || c == 'M' || c == 'W' || c == 'w' ? 0.8 : (c >= 'A' && c <= 'Z') ? 0.68 : 0.52;
}

void gdi_text(Gdi *g, Pt p, const unsigned int *c, size_t n, const double *dx)
{
	static const char *const families[] = {"sans-serif", "serif", "monospace"};
	const Object *f = &g->s.font;
	double m[6], pg[6], size, width = 0, x, turn, sx, up, w, co, si;
	Text *t = &g->body;
	size_t i, last = n;
	int drawn = 0;
	Pt q;
	if (!n)
		return;
	/* the end of a text has blanks that would move it when it is centred */
	while (last && c[last - 1] == ' ')
		last--;
	for (i = 0; i < last && !drawn; i++)
		drawn = sign(c[i]) >= 0;
	matrix(g, m);
	page(g, pg);
	/* texts stand upright whichever way the axes of the page go */
	turn = atan2(g->s.world[1], g->s.world[0]);
	sx = sqrt(g->s.world[0] * g->s.world[0] + g->s.world[1] * g->s.world[1]) * fabs(pg[0]) * g->k;
	size = sqrt(g->s.world[2] * g->s.world[2] + g->s.world[3] * g->s.world[3]) * fabs(pg[3]) * g->k * fabs(f->height);
	if (f->height > 0)
		size *= 0.89;      /* the height of the cell, and not of the letters */
	else if (f->height == 0)
		size = 12 * g->px[1] * 25.4 / 96 * g->k;
	if (!(size > 0.01))
		return;
	turn -= f->turn * PI / 180;
	for (i = 0; i < n; i++)
		width += dx ? dx[i] * sx : (advance(c[i], f->family) * size + g->s.extra * sx);
	q = apply(m, (g->s.align & 1) ? g->s.at : p);
	co = cos(turn);
	si = sin(turn);
	x = (g->s.align & 6) == 6 ? -width / 2 : (g->s.align & 6) == 2 ? -width : 0;
	up = (g->s.align & 24) == 24 ? 0 : (g->s.align & 24) == 8 ? -0.21 * size : 0.905 * size;
	if (g->s.align & 1)
	{
		/* the next text goes on from there */
		const double v = sx > 0 ? width / sx : 0;
		g->s.at.x += (g->s.align & 6) == 2 ? -v : (g->s.align & 6) == 6 ? 0 : v;
	}
	seen(g, q);
	seen(g, pt(q.x + (x + width) * co, q.y + (x + width) * si));
	seen(g, pt(q.x + si * size, q.y - co * size));
	if (!last && !g->s.opaque)
		return;
	open_clip(g);
	str(g, t, "<g transform=\"matrix(");
	num(g, t, co);
	str(g, t, " ");
	num(g, t, si);
	str(g, t, " ");
	num(g, t, -si);
	str(g, t, " ");
	num(g, t, co);
	str(g, t, " ");
	num(g, t, q.x);
	str(g, t, " ");
	num(g, t, q.y);
	str(g, t, ")\">");
	if (g->s.opaque && width > 0)
	{
		str(g, t, "<rect");
		attr(g, t, "x", x);
		attr(g, t, "y", up - 0.905 * size);
		attr(g, t, "width", width);
		attr(g, t, "height", 1.115 * size);
		str(g, t, " fill=\"");
		color(g, t, g->s.paper);
		str(g, t, "\"/>");
	}
	if (last)
	{
		str(g, t, "<text xml:space=\"preserve\"");
		attr(g, t, "y", up);
		attr(g, t, "font-size", size);
		str(g, t, " font-family=\"");
		str(g, t, families[f->family]);
		str(g, t, "\" fill=\"");
		color(g, t, g->s.ink);
		str(g, t, "\"");
		if (f->weight >= 600)
			str(g, t, " font-weight=\"bold\"");
		if (f->italic)
			str(g, t, " font-style=\"italic\"");
		if (dx || g->s.extra != 0 || drawn)
		{
			str(g, t, " x=\"");
			for (i = 0, w = x; i < last; i++)
			{
				if (i)
					str(g, t, " ");
				num(g, t, w);
				w += dx ? dx[i] * sx : advance(c[i], f->family) * size + g->s.extra * sx;
			}
			str(g, t, "\">");
		}
		else
		{
			attr(g, t, "x", (g->s.align & 6) ? 0 : x);
			str(g, t, (g->s.align & 6) == 6 ? " text-anchor=\"middle\">" : (g->s.align & 6) == 2 ? " text-anchor=\"end\">" : ">");
		}
		for (i = 0; i < last; i++)
			letter(g, t, c[i] < 32 || c[i] == 0xFFFD || (c[i] >= 0xE000 && c[i] < 0xF900) || (drawn && sign(c[i]) >= 0) ? ' ' : c[i]);
		str(g, t, "</text>");
		for (i = 0, w = x; drawn && i < last; i++)
		{
			const int k = sign(c[i]);
			if (k >= 0)
			{
				const char *path = signs[k].path;
				str(g, t, "<path transform=\"matrix(");
				num(g, t, size / 100);
				str(g, t, " 0 0 ");
				num(g, t, -size / 100);
				str(g, t, " ");
				num(g, t, w);
				str(g, t, " ");
				num(g, t, up);
				str(g, t, ")\" stroke-width=\"");
				str(g, t, f->weight >= 600 ? "9" : "5");
				str(g, t, "\" stroke=\"");
				color(g, t, g->s.ink);
				str(g, t, "\" fill=\"");
				if (*path == 'F')
				{
					color(g, t, g->s.ink);
					path++;
				}
				else
					str(g, t, "none");
				str(g, t, "\" d=\"");
				str(g, t, path);
				str(g, t, "\"/>");
			}
			w += dx ? dx[i] * sx : advance(c[i], f->family) * size + g->s.extra * sx;
		}
		for (i = 0; i < 2; i++)
			if (i ? f->strike : f->underline)
			{
				str(g, t, "<rect");
				attr(g, t, "x", x);
				attr(g, t, "y", up + (i ? -0.3 : 0.1) * size);
				attr(g, t, "width", width);
				attr(g, t, "height", 0.06 * size > THIN ? 0.06 * size : THIN);
				str(g, t, " fill=\"");
				color(g, t, g->s.ink);
				str(g, t, "\"/>");
			}
	}
	str(g, t, "</g>");
	close_clip(g);
	g->drawn++;
}

/* ---- pictures ---- */

static unsigned int le16(const u8 *p) { return p[0] | (unsigned int)p[1] << 8; }
static unsigned int le32(const u8 *p) { return le16(p) | le16(p + 2) << 16; }

void gdi_picture_free(Picture *p)
{
	free(p->rgba);
	memset(p, 0, sizeof(*p));
}

static u8 part(unsigned int v, unsigned int mask)
{
	unsigned int low = 0, most;
	if (!mask)
		return 0;
	while (!(mask >> low & 1))
		low++;
	most = mask >> low;
	return (u8)((double)((v & mask) >> low) * 255 / most + 0.5);
}

/* RLE8 and RLE4: rows from the bottom, as indices. */
static void unpack(const u8 *s, size_t n, u8 *out, unsigned int w, unsigned int h, int four)
{
	size_t i = 0;
	unsigned int x = 0, y = 0, k;
	while (i + 1 < n && y < h)
	{
		const unsigned int c = s[i], v = s[i + 1];
		i += 2;
		if (c)
			for (k = 0; k < c; k++, x++)
			{
				if (x < w)
					out[(size_t)y * w + x] = (u8)(four ? (k & 1 ? v & 15 : v >> 4) : v);
			}
		else if (v == 0)
		{
			x = 0;
			y++;
		}
		else if (v == 1)
			break;
		else if (v == 2)
		{
			if (i + 1 >= n)
				break;
			x += s[i];
			y += s[i + 1];
			i += 2;
		}
		else
		{
			const size_t bytes = four ? (v + 1) / 2 : v;
			if (bytes > n - i)
				break;
			for (k = 0; k < v; k++, x++)
				if (x < w)
					out[(size_t)y * w + x] = (u8)(four ? (k & 1 ? s[i + k / 2] & 15 : s[i + k / 2] >> 4) : s[i + k]);
			i += bytes + (bytes & 1);
		}
	}
}

int gdi_dib(const u8 *info, size_t info_size, const u8 *bits, size_t bits_size, Picture *p, int *bottom_up)
{
	unsigned int head, w, h, bpp, how = 0, used = 0, colors = 0, entry = 4, mask[4] = {0, 0, 0, 0}, x, y;
	const u8 *table;
	u8 *index = NULL;
	size_t row;
	int up = 1;
	memset(p, 0, sizeof(*p));
	if (info_size < 12)
		return 0;
	head = le32(info);
	if (head == 12)
	{
		w = le16(info + 4);
		h = le16(info + 6);
		bpp = le16(info + 10);
		entry = 3;
	}
	else
	{
		if (head < 40 || info_size < 40 || head > info_size)
			return 0;
		w = le32(info + 4);
		h = le32(info + 8);
		if (h >> 31)
		{
			h = 0u - h;
			up = 0;
		}
		bpp = le16(info + 14);
		how = le32(info + 16);
		used = le32(info + 32);
	}
	*bottom_up = up;
	if (how == 4 || how == 5)
	{
		p->file = bits;
		p->file_size = bits_size;
		p->jpeg = how == 4;
		p->w = w;
		p->h = h;
		return bits_size > 8;
	}
	if (!w || !h || w > 16384 || h > 16384 || (size_t)w * h > 64u << 20 || how > 3)
		return 0;
	table = info + head;
	if (bpp <= 8)
	{
		if (bpp != 1 && bpp != 4 && bpp != 8)
			return 0;
		colors = used && used <= 1u << bpp ? used : 1u << bpp;
		if (colors > (info_size - head) / entry)
			colors = (unsigned int)((info_size - head) / entry);
	}
	else if (how == 3)
	{
		const u8 *q = head >= 52 ? info + 40 : table;
		if (q + 12 > info + info_size)
			return 0;
		for (x = 0; x < 3; x++)
			mask[x] = le32(q + 4 * x);
		if (head >= 56)
			mask[3] = le32(info + 52);
	}
	else if (bpp == 16)
	{
		mask[0] = 0x7C00;
		mask[1] = 0x3E0;
		mask[2] = 0x1F;
	}
	else if (bpp != 24 && bpp != 32)
		return 0;
	row = (((size_t)w * bpp + 31) / 32) * 4;
	if ((how == 0 || how == 3) && bits_size / row < h)
	{
		/* cut short: what is there; the rest stays transparent */
		if (!bits_size)
			return 0;
	}
	p->rgba = calloc((size_t)w * h, 4);
	if (!p->rgba)
		return 0;
	p->w = w;
	p->h = h;
	if (how == 1 || how == 2)
	{
		index = calloc(w, h);
		if (!index || bpp > 8)
		{
			free(index);
			gdi_picture_free(p);
			return 0;
		}
		unpack(bits, bits_size, index, w, h, how == 2);
	}
	for (y = 0; y < h; y++)
	{
		const u8 *s = index ? index + (size_t)y * w : bits + (size_t)y * row;
		u8 *q = p->rgba + (size_t)(up ? h - 1 - y : y) * w * 4;
		if (!index && ((size_t)y + 1) * row > bits_size + 3)
			break;
		for (x = 0; x < w; x++, q += 4)
		{
			q[3] = 255;
			if (index || bpp <= 8)
			{
				const unsigned int c = index || bpp == 8 ? s[x] : bpp == 4 ? s[x / 2] >> (x & 1 ? 0 : 4) & 15 : s[x / 8] >> (7 - x % 8) & 1;
				if (c < colors)
				{
					const u8 *e = table + (size_t)c * entry;
					q[0] = e[2];
					q[1] = e[1];
					q[2] = e[0];
				}
			}
			else if (mask[0] || mask[1] || mask[2])
			{
				const unsigned int v = bpp == 16 ? le16(s + 2 * x) : le32(s + 4 * x);
				q[0] = part(v, mask[0]);
				q[1] = part(v, mask[1]);
				q[2] = part(v, mask[2]);
				if (mask[3])
					q[3] = part(v, mask[3]);
				else if (bpp == 32 && !((mask[0] | mask[1] | mask[2]) >> 24))
					q[3] = (u8)(v >> 24);
			}
			else
			{
				const u8 *e = s + (size_t)x * (bpp / 8);
				q[0] = e[2];
				q[1] = e[1];
				q[2] = e[0];
				if (bpp == 32)
					q[3] = e[3];
			}
		}
	}
	free(index);
	return 1;
}

static void base64(Gdi *g, Text *t, const u8 *s, size_t n)
{
	static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	char b[4];
	size_t i;
	for (i = 0; i < n && !g->err; i += 3)
	{
		const unsigned int v = (unsigned int)s[i] << 16 | (i + 1 < n ? s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
		b[0] = set[v >> 18];
		b[1] = set[v >> 12 & 63];
		b[2] = i + 1 < n ? set[v >> 6 & 63] : '=';
		b[3] = i + 2 < n ? set[v & 63] : '=';
		put(g, t, b, 4);
	}
}

static u8 *be32(u8 *p, unsigned int v)
{
	p[0] = (u8)(v >> 24);
	p[1] = (u8)(v >> 16);
	p[2] = (u8)(v >> 8);
	p[3] = (u8)v;
	return p + 4;
}

static unsigned int crc(const u8 *s, size_t n)
{
	unsigned int c = 0xFFFFFFFFu, k;
	while (n--)
		for (c ^= *s++, k = 0; k < 8; k++)
			c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
	return ~c;
}

/* A PNG whose data are not compressed: it is read again at once. */
static u8 *png(const u8 *rgba, unsigned int w, unsigned int h, size_t *size)
{
	const size_t row = (size_t)w * 4 + 1, raw = row * h, blocks = raw / 65535 + 1, data = 2 + raw + 5 * blocks + 4;
	u8 *out = malloc(8 + 25 + 12 + data + 12), *p, *from;
	unsigned int a = 1, b = 0;
	size_t i;
	if (!out)
		return NULL;
	memcpy(out, "\x89PNG\r\n\x1a\n", 8);
	p = be32(out + 8, 13);
	from = p;
	memcpy(p, "IHDR", 4);
	p = be32(be32(p + 4, w), h);
	memcpy(p, "\x08\x06\0\0\0", 5);
	p = be32(p + 5, crc(from, 17));
	p = be32(p, (unsigned int)data);
	from = p;
	memcpy(p, "IDAT\x78\x01", 6);
	p += 6;
	for (i = 0; i < raw; i++)
	{
		u8 v;
		if (i % 65535 == 0)
		{
			const size_t left = raw - i, n = left < 65535 ? left : 65535;
			*p++ = left <= 65535;
			*p++ = (u8)n;
			*p++ = (u8)(n >> 8);
			*p++ = (u8)~n;
			*p++ = (u8)(~n >> 8);
		}
		v = i % row ? rgba[(i / row) * w * 4 + i % row - 1] : 0;
		*p++ = v;
		a = (a + v) % 65521;
		b = (b + a) % 65521;
	}
	p = be32(p, b << 16 | a);
	p = be32(p, crc(from, (size_t)(p - from)));
	p = be32(p, 0);
	memcpy(p, "IEND", 4);
	p = be32(p + 4, crc(p, 4));
	*size = (size_t)(p - out);
	return out;
}

static void image(Gdi *g, Text *t, const Picture *p)
{
	str(g, t, "<image width=\"");
	whole(g, t, (long)p->w);
	str(g, t, "\" height=\"");
	whole(g, t, (long)p->h);
	str(g, t, "\" preserveAspectRatio=\"none\" href=\"data:image/");
	str(g, t, p->file && p->jpeg ? "jpeg" : "png");
	str(g, t, ";base64,");
	if (p->file)
		base64(g, t, p->file, p->file_size);
	else
	{
		size_t n = 0;
		u8 *s = png(p->rgba, p->w, p->h, &n);
		if (!s)
			g->err = 1;
		else
			base64(g, t, s, n);
		free(s);
	}
	str(g, t, "\"/>");
}

void gdi_picture(Gdi *g, Picture *p, double x, double y, double w, double h, double sx, double sy, double sw, double sh, int rop, double opacity, int alpha, long key)
{
	double m[6], a[6] = {1, 0, 0, 1, 0, 0};
	int i;
	if (sw < 0) { sx += sw; sw = -sw; x += w; w = -w; }
	if (sh < 0) { sy += sh; sh = -sh; y += h; h = -h; }
	if (!(sw >= 1) || !(sh >= 1) || w == 0 || h == 0 || !p->w || !p->h || rop == 0xAA)
		return;
	if (p->rgba)
	{
		/* only the part that is asked for */
		const long l = (long)sx < 0 ? 0 : (long)sx, u = (long)sy < 0 ? 0 : (long)sy;
		const long r = sx + sw > p->w ? (long)p->w : (long)(sx + sw), b = sy + sh > p->h ? (long)p->h : (long)(sy + sh);
		size_t n, k;
		long j;
		if (r <= l || b <= u)
			return;
		for (j = u; j < b; j++)
			memmove(p->rgba + (size_t)(j - u) * (size_t)(r - l) * 4, p->rgba + ((size_t)j * p->w + (size_t)l) * 4, (size_t)(r - l) * 4);
		x += (l - sx) / sw * w;
		y += (u - sy) / sh * h;
		w *= (r - l) / sw;
		h *= (b - u) / sh;
		p->w = (unsigned int)(r - l);
		p->h = (unsigned int)(b - u);
		n = (size_t)p->w * p->h;
		for (k = 0; k < n; k++)
		{
			u8 *q = p->rgba + k * 4;
			if (alpha)
			{
				/* colours that have been multiplied by it */
				for (i = 0; i < 3; i++)
					q[i] = q[3] ? (u8)(q[i] >= q[3] ? 255 : q[i] * 255 / q[3]) : 0;
				continue;
			}
			q[3] = 255;
			if (rop == 0x33 || rop == 0x44)   /* turned over */
				for (i = 0; i < 3; i++)
					q[i] = (u8)~q[i];
			/* the two steps of a picture with a mask: white leaves what is under, and
			 * so does black in the other one */
			if ((rop == 0x88 || rop == 0xC0) && q[0] > 250 && q[1] > 250 && q[2] > 250)
				q[3] = 0;
			if ((rop == 0xEE || rop == 0x66 || rop == 0xBB) && q[0] < 5 && q[1] < 5 && q[2] < 5)
				q[3] = 0;
			if (key >= 0 && ((long)q[0] << 16 | q[1] << 8 | q[2]) == key)
				q[3] = 0;
		}
	}
	matrix(g, m);
	a[0] = w / p->w;
	a[3] = h / p->h;
	a[4] = x;
	a[5] = y;
	gdi_transform(m, a, m);
	seen(g, apply(m, pt(0, 0)));
	seen(g, apply(m, pt(p->w, p->h)));
	open_clip(g);
	str(g, &g->body, "<g transform=\"matrix(");
	for (i = 0; i < 6; i++)
	{
		if (i)
			str(g, &g->body, " ");
		num(g, &g->body, m[i]);
	}
	str(g, &g->body, ")\"");
	if (opacity < 1)
		attr(g, &g->body, "opacity", opacity);
	str(g, &g->body, ">");
	image(g, &g->body, p);
	str(g, &g->body, "</g>");
	close_clip(g);
	g->drawn++;
}

int gdi_pattern(Gdi *g, Picture *p)
{
	const int id = ++g->ids;
	Text *t = &g->defs;
	size_t i;
	/* a pixel of it is one of the screen */
	const double k = SIDE / 1000;
	for (i = 0; p->rgba && i < (size_t)p->w * p->h; i++)
		p->rgba[i * 4 + 3] = 255;
	str(g, t, "<pattern id=\"p");
	whole(g, t, id);
	str(g, t, "\" patternUnits=\"userSpaceOnUse\"");
	attr(g, t, "width", p->w * k);
	attr(g, t, "height", p->h * k);
	str(g, t, "><g transform=\"scale(");
	num(g, t, k);
	str(g, t, ")\">");
	image(g, t, p);
	str(g, t, "</g></pattern>\n");
	return id;
}

/* ---- the drawing ---- */

int gdi_finish(Gdi *g, double x, double y, double w, double h, double width, double height, char **svg, size_t *size)
{
	Text t;
	memset(&t, 0, sizeof(t));
	if (g->err)
		return MF_ERR_MEMORY;
	if (!g->drawn)
		return MF_ERR_EMPTY;
	str(g, &t, "<svg xmlns=\"http://www.w3.org/2000/svg\"");
	attr(g, &t, "width", width);
	attr(g, &t, "height", height);
	str(g, &t, " viewBox=\"");
	num(g, &t, x * g->k);
	str(g, &t, " ");
	num(g, &t, y * g->k);
	str(g, &t, " ");
	num(g, &t, w * g->k);
	str(g, &t, " ");
	num(g, &t, h * g->k);
	str(g, &t, "\" preserveAspectRatio=\"none\">\n");
	if (g->defs.n)
	{
		str(g, &t, "<defs>\n");
		append(g, &t, &g->defs);
		str(g, &t, "</defs>\n");
	}
	append(g, &t, &g->body);
	str(g, &t, "</svg>\n");
	if (g->err)
	{
		free(t.s);
		return MF_ERR_MEMORY;
	}
	*svg = t.s;
	*size = t.n;
	return MF_OK;
}
