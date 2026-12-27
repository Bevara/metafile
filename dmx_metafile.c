/*
 *			GPAC - Multimedia Framework C SDK
 *
 *  This file is part of GPAC / Windows metafile filter: WMF and EMF drawings, passed on
 *  to lunasvg as SVG.
 *
 *  The reader (metafile.c, mf_wmf.c, mf_emf.c, gdi.c) has no GPAC dependency, see
 *  metafile.h.
 */

#include <gpac/filters.h>
#include <gpac/constants.h>
#include <stdlib.h>
#include <string.h>

#include "metafile.h"

typedef struct
{
	GF_FilterPid *ipid, *opid;
	Bool done;
} GF_MetafileDmxCtx;

static GF_Err metafiledmx_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	GF_MetafileDmxCtx *ctx = (GF_MetafileDmxCtx *)gf_filter_get_udta(filter);

	if (is_remove)
	{
		if (ctx->opid)
			gf_filter_pid_remove(ctx->opid);
		ctx->opid = ctx->ipid = NULL;
		return GF_OK;
	}
	if (!gf_filter_pid_check_caps(pid))
		return GF_NOT_SUPPORTED;

	ctx->ipid = pid;
	gf_filter_pid_set_framing_mode(pid, GF_TRUE);
	if (!ctx->opid)
		ctx->opid = gf_filter_pid_new(filter);
	if (!ctx->opid)
		return GF_OUT_OF_MEM;
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_FILE));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_FILE_EXT, &PROP_STRING("svg"));
	return GF_OK;
}

static Bool metafiledmx_process_event(GF_Filter *filter, const GF_FilterEvent *evt)
{
	return GF_FALSE;
}

static void free_text(GF_Filter *filter, GF_FilterPid *pid, GF_FilterPacket *pck)
{
	u32 size;
	free((void *)gf_filter_pck_get_data(pck, &size));
}

static GF_Err metafiledmx_process(GF_Filter *filter)
{
	GF_MetafileDmxCtx *ctx = (GF_MetafileDmxCtx *)gf_filter_get_udta(filter);
	GF_FilterPacket *pck, *dst;
	const u8 *data;
	char *text = NULL;
	size_t len = 0;
	u32 size;
	int res;
	GF_Err e;

	if (ctx->done)
		return GF_EOS;
	pck = gf_filter_pid_get_packet(ctx->ipid);
	if (!pck)
	{
		if (!gf_filter_pid_is_eos(ctx->ipid))
			return GF_OK;
		gf_filter_pid_set_eos(ctx->opid);
		return GF_EOS;
	}
	data = gf_filter_pck_get_data(pck, &size);
	if (!data)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_IO_ERR;
	}
	ctx->done = GF_TRUE;
	res = metafile_to_svg(data, size, &text, &len);
	gf_filter_pid_drop_packet(ctx->ipid);
	if ((res == MF_OK) && (len < 0x7FFFFFFF))
	{
		dst = gf_filter_pck_new_shared(ctx->opid, (u8 *)text, (u32)len, free_text);
		if (dst)
		{
			gf_filter_pck_set_framing(dst, GF_TRUE, GF_TRUE);
			gf_filter_pck_set_sap(dst, GF_FILTER_SAP_1);
			e = gf_filter_pck_send(dst);
		}
		else
		{
			free(text);
			e = GF_OUT_OF_MEM;
		}
		gf_filter_pid_set_eos(ctx->opid);
		return e ? e : GF_EOS;
	}
	free(text);
	GF_LOG(GF_LOG_ERROR, GF_LOG_CONTAINER, ("[MetafileDmx] %s\n", res == MF_ERR_MEMORY ? "Not enough memory" : res == MF_ERR_EMPTY ? "Nothing drawn in this file" : res == MF_ERR_PLUS ? "Drawn with EMF+ records only, which are not read" : "Truncated or malformed file"));
	gf_filter_pid_set_eos(ctx->opid);
	return res == MF_ERR_MEMORY ? GF_OUT_OF_MEM : res == MF_ERR_BITSTREAM ? GF_NON_COMPLIANT_BITSTREAM : GF_NOT_SUPPORTED;
}

/* No MIME type here: a filter that has some is only given the files that come with
 * one of them, and web servers have types of their own for these. */
static const GF_FilterCapability MetafileDmxCaps[] =
	{
		CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
		CAP_STRING(GF_CAPS_INPUT, GF_PROP_PID_FILE_EXT, "wmf|emf"),
		CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_FILE),
};

GF_FilterRegister MetafileDmxRegister = {
	.name = "metafiledmx",
	GF_FS_SET_DESCRIPTION("Windows metafile reader")
		GF_FS_SET_HELP("This filter reads the drawings of Windows, WMF and EMF, and passes them on to lunasvg as SVG.")
			.private_size = sizeof(GF_MetafileDmxCtx),
	.flags = GF_FS_REG_HIDE_WEIGHT,
	SETCAPS(MetafileDmxCaps),
	.configure_pid = metafiledmx_configure_pid,
	.process = metafiledmx_process,
	.process_event = metafiledmx_process_event,
};

const GF_FilterRegister *EMSCRIPTEN_KEEPALIVE metafiledmx_register(GF_FilterSession *session)
{
	return &MetafileDmxRegister;
}

#include "filter_register.h"
__attribute__((constructor))
void register_metafiledmx(void)
{
	gf_filter_auto_register("metafiledmx", metafiledmx_register);
}
