/*
 *  Windows metafiles (WMF, EMF) written as SVG - see metafile.h.
 */

#include "metafile.h"
#include "gdi.h"

#include <string.h>

int metafile_to_svg(const unsigned char *data, size_t size, char **svg, size_t *svg_size)
{
	Gdi g;
	int err;
	*svg = NULL;
	*svg_size = 0;
	if (size < 24)
		return MF_ERR_BITSTREAM;
	gdi_init(&g);
	if (size >= 88 && !memcmp(data, "\x01\0\0", 4) && !memcmp(data + 40, " EMF", 4))
		err = mf_read_emf(&g, data, size, svg, svg_size);
	else
		err = mf_read_wmf(&g, data, size, svg, svg_size);
	gdi_free(&g);
	return err;
}
