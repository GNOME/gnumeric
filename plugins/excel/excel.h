/**
 * excel.h: Excel support interface to gnumeric
 *
 * Authors:
 *    Jody Goldberg (jody@gnome.org)
 *    Michael Meeks (michael@ximian.com)
 *
 * (C) 1998-2001 Michael Meeks
 * (C) 2002-2005 Jody Goldberg
 * Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 **/
#ifndef GNM_MS_EXCEL_H_
#define GNM_MS_EXCEL_H_

#include <gnumeric.h>
#include "ms-biff.h"

void excel_read_workbook (GOIOContext *context, WorkbookView *new_wb,
			  GsfInput *input,
			  gboolean *is_double_stream_file,
			  char const *opt_enc);

typedef struct XLSExporter_	 ExcelWriteState;
void		 excel_write_state_free (ExcelWriteState *ewb);
ExcelWriteState *excel_write_state_new  (GOIOContext *context, WorkbookView const *wbv,
					 gboolean biff7, gboolean biff8);

void excel_write_v7 (ExcelWriteState *ewb, GsfOutfile *output);
void excel_write_v8 (ExcelWriteState *ewb, GsfOutfile *output);

typedef struct {
	guint8 r, g, b;
} ExcelPaletteEntry;
extern ExcelPaletteEntry const excel_default_palette_v8[];
extern ExcelPaletteEntry const excel_default_palette_v7[];

#define EXCEL_DEF_PAL_LEN   56

extern  char const *excel_builtin_formats[];
#define EXCEL_BUILTIN_FORMAT_LEN 0x32

#define ROW_BLOCK_MAX_LEN 32

#define	CODENAME_KEY	"XL_CODENAME_utf8"

#endif /* GNM_MS_EXCEL_H_ */
