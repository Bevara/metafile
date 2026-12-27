/*
 *  Windows metafiles (WMF, EMF) written as SVG - called by dmx_metafile.c. No
 *  dependency on GPAC or emscripten: it also builds natively.
 */

#ifndef _METAFILE_H_
#define _METAFILE_H_

#include <stddef.h>

#define MF_OK             0
#define MF_ERR_MEMORY    -1
#define MF_ERR_BITSTREAM -2
#define MF_ERR_PLUS      -3   /* drawn with EMF+ records only */
#define MF_ERR_EMPTY     -4   /* nothing that is drawn */

/* *svg is malloc()'d. */
int metafile_to_svg(const unsigned char *data, size_t size, char **svg, size_t *svg_size);

#endif
