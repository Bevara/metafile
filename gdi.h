/*
 *  What the records of WMF and EMF files ask of Windows' GDI, written as SVG
 *  (gdi.c); mf_wmf.c and mf_emf.c read the records. C library only.
 */

#ifndef _GDI_H_
#define _GDI_H_

#include <stddef.h>

typedef unsigned char u8;

typedef struct
{
	char *s;
	size_t n, cap;
} Text;

typedef struct { double x, y; } Pt;

typedef enum { OBJ_NONE, OBJ_PEN, OBJ_BRUSH, OBJ_FONT, OBJ_OTHER } ObjectType;

typedef struct
{
	ObjectType type;
	int style;             /* of a pen: 0 solid, 1 dashes, 2 dots, 3 and 4 both, 5 none
	                          of a brush: 0 solid, 1 none, 2 hatched, 3 a picture */
	double width;          /* in logical units; 0: as thin as can be */
	int cap, join;         /* 0 round, 1 square or bevel, 2 flat or miter */
	unsigned int color;    /* 0xRRGGBB */
	int hatch;             /* or the number of the pattern of a picture */
	double height, wide;   /* of a font */
	int weight, italic, underline, strike, charset;
	double turn;           /* degrees, against the clock */
	int family;            /* 0 sans serif, 1 serif, 2 fixed width */
	int symbol;            /* 1: the Symbol font, 2: another one of signs */
} Object;

typedef struct
{
	double world[6];       /* x' = 0 x + 2 y + 4, y' = 1 x + 3 y + 5 */
	double worg[2], wext[2], vorg[2], vext[2];
	int mode;              /* the mapping mode, 1 to 8 */
	Object pen, brush, font;
	unsigned int ink, paper;
	int opaque;            /* the background of texts and hatches is painted */
	int winding;
	int align;
	int rop;
	int clip;              /* 0: none */
	double miter;
	double extra;          /* between characters */
	Pt at;
} State;

typedef struct
{
	unsigned int w, h;
	u8 *rgba;
	const u8 *file;        /* a JPEG or PNG as it is, instead */
	size_t file_size;
	int jpeg;
} Picture;

typedef struct
{
	Text body, defs, path;
	int in_path, path_open;
	Pt start;              /* of the figure of the path */
	State s, *saved;
	size_t nsaved;
	Object *obj;
	size_t nobj;
	int ids;
	int err;               /* out of memory */
	int clockwise;
	int drawn;             /* elements written */
	double px[2];          /* device units in a millimetre */
	int flip;              /* Y goes the other way (mf_emf.c) */
	double k;              /* device units to those of the drawing */
	double lo[2], hi[2];   /* what the points span, in device units */
} Gdi;

int gdi_init(Gdi *g);
void gdi_free(Gdi *g);
/* The picture, from what it shows of the device, and its size in pixels. */
int gdi_finish(Gdi *g, double x, double y, double w, double h, double width, double height, char **svg, size_t *size);

Object *gdi_object(Gdi *g, size_t i);    /* a place for it, NULL if out of memory */
void gdi_select(Gdi *g, const Object *o);
void gdi_stock(Gdi *g, unsigned int i);
void gdi_save(Gdi *g);
void gdi_restore(Gdi *g, int which);
void gdi_font_name(Object *f, const char *name);
void gdi_transform(double *r, const double *a, const double *b);  /* a, then b */

void gdi_move(Gdi *g, Pt p);
void gdi_line(Gdi *g, Pt p);
void gdi_bezier(Gdi *g, const Pt *p);    /* three points, from where it is */
void gdi_close(Gdi *g);
/* Between these two what is drawn is one shape; paint: 1 its line, 2 its inside. */
void gdi_begin(Gdi *g);
void gdi_end(Gdi *g, int paint);
void gdi_rect(Gdi *g, double l, double t, double r, double b, double w, double h);  /* with round corners */
typedef enum { ARC, ARC_TO, CHORD, PIE, ELLIPSE } Arc;
void gdi_arc(Gdi *g, double l, double t, double r, double b, Pt from, Pt to, Arc kind);

void gdi_begin_path(Gdi *g);
void gdi_end_path(Gdi *g);
void gdi_paint_path(Gdi *g, int paint);
/* The path as a clip; how: 1 and, 4 without, 5 instead of the present one. */
void gdi_clip_path(Gdi *g, int how);
void gdi_clip_rects(Gdi *g, const double (*r)[4], size_t n, int how, int logical);
void gdi_no_clip(Gdi *g);

void gdi_fill_rect(Gdi *g, double x, double y, double w, double h, unsigned int color);
void gdi_brush_rect(Gdi *g, double x, double y, double w, double h);
/* n characters at p; dx: how far each one takes, or NULL. */
void gdi_text(Gdi *g, Pt p, const unsigned int *c, size_t n, const double *dx);
unsigned int gdi_char(const Object *font, unsigned int byte);
/* The character at s[*i], of one byte or two; *i goes on to its last byte. */
unsigned int gdi_next(const Object *font, const u8 *s, size_t n, size_t *i);

/* A device independent bitmap: its header, colours and bits. 0 if it is not read. */
int gdi_dib(const u8 *info, size_t info_size, const u8 *bits, size_t bits_size, Picture *p, int *bottom_up);
/* Its part x, y, w, h put in a rectangle; rop: how, as the last byte but one of the
 * operations of GDI: 0xCC copies. key: a colour that is not drawn, or -1. */
void gdi_picture(Gdi *g, Picture *p, double x, double y, double w, double h, double sx, double sy, double sw, double sh, int rop, double opacity, int alpha, long key);
int gdi_pattern(Gdi *g, Picture *p);
void gdi_picture_free(Picture *p);
void gdi_gradient(Gdi *g, const Pt *p, const unsigned int *color, int vertical);

int mf_read_wmf(Gdi *g, const u8 *data, size_t size, char **svg, size_t *svg_size);
int mf_read_emf(Gdi *g, const u8 *data, size_t size, char **svg, size_t *svg_size);

#endif
