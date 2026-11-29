/*
 * psiconv-read.c : Routines to read Psion 5 series Sheet files
 *
 * Copyright (C) 2001 Frodo Looijaard (frodol@dds.nl)
 * Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301
 * USA
 */

/* Search for `TODO' for a list of things to do */

/* TODO: Limit the number of include files a bit */
#include <gnumeric-config.h>
#include <glib/gi18n-lib.h>
#include <gnumeric.h>
#include "psiconv-plugin.h"
#include <application.h>
#include <expr.h>
#include <value.h>
#include <sheet.h>
#include <number-match.h>
#include <cell.h>
#include <parse-util.h>
#include <sheet-style.h>
#include <style.h>
#include <style-border.h>
#include <style-color.h>
#include <selection.h>
#include <position.h>
#include <ranges.h>
#include <goffice/goffice.h>
#include <workbook-view.h>
#include <workbook.h>

#include <string.h>
#include <stdlib.h>

#include <psiconv/parse.h>

// Convert a NUL-terminated UTF-16 string.  Unpaired surrogates, which make
// g_utf16_to_utf8 fail, are replaced by U+FFFD instead of losing the string.
static GnmValue *
psi_new_string (psiconv_ucs2 const *data)
{
	GString *str;

	if (data == NULL)
		return NULL;

	str = g_string_new (NULL);
	while (*data) {
		gunichar uc = *data++;
		if (uc >= 0xd800 && uc < 0xdc00 && *data >= 0xdc00 && *data < 0xe000) {
			uc = 0x10000 + ((uc - 0xd800) << 10) + (*data++ - 0xdc00);
		} else if (uc >= 0xd800 && uc < 0xe000) {
			uc = 0xfffd;
		}
		g_string_append_unichar (str, uc);
	}
	return value_new_string_nocopy (g_string_free (str, FALSE));
}

// Sanity limit for sizes taken from the file, in points
#define PSI_MAX_SIZE_PTS 10000.

static gboolean
psi_size_ok (double cm)
{
	// Also rejects NaN
	return cm > 0. && cm / 2.54 * 72. <= PSI_MAX_SIZE_PTS;
}


static void
set_format (GnmStyle *style, const psiconv_sheet_numberformat psi_numberformat)
{
	GString *fmt = g_string_new (NULL);
	int i, n;

	/* TODO: Dates and times are still wrong. What about localisation? */
        if (psi_numberformat->code == psiconv_numberformat_fixeddecimal) {
		g_string_append (fmt, "0");
        } else if (psi_numberformat->code == psiconv_numberformat_scientific) {
		g_string_append (fmt, "0");
        } else if (psi_numberformat->code == psiconv_numberformat_currency) {
		/* TODO: Determine currency symbol somehow */
		g_string_append (fmt, "$0");
	} else if (psi_numberformat->code == psiconv_numberformat_percent) {
		g_string_append (fmt, "0");
	} else if (psi_numberformat->code == psiconv_numberformat_triads) {
		g_string_append (fmt, "#,##0");
	} else if (psi_numberformat->code == psiconv_numberformat_text) {
		g_string_append (fmt, "@");
	} else if (psi_numberformat->code == psiconv_numberformat_date_dmm) {
		g_string_append (fmt, "d-mm");
	} else if (psi_numberformat->code == psiconv_numberformat_date_mmd) {
		g_string_append (fmt, "mm-d");
	} else if (psi_numberformat->code == psiconv_numberformat_date_ddmmyy) {
		g_string_append (fmt, "dd-mm-yy");
	} else if (psi_numberformat->code == psiconv_numberformat_date_mmddyy) {
		g_string_append (fmt, "mm-dd-yy");
	} else if (psi_numberformat->code == psiconv_numberformat_date_yymmdd) {
		g_string_append (fmt, "yy-mm-dd");
	} else if (psi_numberformat->code == psiconv_numberformat_date_dmmm) {
		g_string_append (fmt, "d mmm");
	} else if (psi_numberformat->code == psiconv_numberformat_date_dmmmyy) {
		g_string_append (fmt, "d mmm yy");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_ddmmmyy) {
		g_string_append (fmt, "dd mmm yy");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_mmm) {
		g_string_append (fmt, "mmm");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_monthname) {
		g_string_append (fmt, "mmmm");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_mmmyy) {
		g_string_append (fmt, "mmm yy");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_monthnameyy) {
		g_string_append (fmt, "mmmm yy");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_date_monthnamedyyyy) {
		g_string_append (fmt, "mmmm d, yyyy");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_ddmmyyyyhhii) {
		g_string_append (fmt, "dd-mm-yyyy h:mm AM/PM");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_ddmmyyyyHHii) {
		g_string_append (fmt, "dd-mm-yyyy h:mm");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_mmddyyyyhhii) {
		g_string_append (fmt, "mm-dd-yyyy h:mm AM/PM");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_mmddyyyyHHii) {
		g_string_append (fmt, "mm-dd-yyyy h:mm");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_yyyymmddhhii) {
		g_string_append (fmt, "yyyy-mm-dd h:mm AM/PM");
	} else if (psi_numberformat->code ==
                   psiconv_numberformat_datetime_yyyymmddHHii) {
		g_string_append (fmt, "yyyy-mm-dd h:mm");
	} else if (psi_numberformat->code == psiconv_numberformat_time_hhii) {
		g_string_append (fmt, "h:mm AM/PM");
	} else if (psi_numberformat->code == psiconv_numberformat_time_hhiiss) {
		g_string_append (fmt, "h:mm:ss AM/PM");
	} else if (psi_numberformat->code == psiconv_numberformat_time_HHii) {
		g_string_append (fmt, "h:mm");
	} else if (psi_numberformat->code == psiconv_numberformat_time_HHiiss) {
		g_string_append (fmt, "h:mm:ss");
	}  /* TODO: Add True/False */

	switch (psi_numberformat->code) {
	case psiconv_numberformat_fixeddecimal:
	case psiconv_numberformat_scientific:
	case psiconv_numberformat_currency:
	case psiconv_numberformat_percent:
	case psiconv_numberformat_triads:
		n = psi_numberformat->decimal;
		if (n > 0) {
			/* Cap at 30, which is Gnumeric's internal limit */
			if (n > 30) n = 30;
			g_string_append_c (fmt, '.');
			for (i = 0; i < n; i++)
				g_string_append_c (fmt, '0');
		}
		break;
	default:
		break;
	}

	if (psi_numberformat->code == psiconv_numberformat_scientific)
		g_string_append (fmt, "E+00");
	else if (psi_numberformat->code == psiconv_numberformat_percent)
		g_string_append (fmt, "%");

	if (fmt->len > 0)
		gnm_style_set_format_text (style, fmt->str);

	g_string_free (fmt, TRUE);
}

static GnmColor *
get_color (const psiconv_color color)
{
	return gnm_color_new_rgb8 (color->red, color->green, color->blue);
}

static void
set_layout (GnmStyle * style,const psiconv_sheet_cell_layout psi_layout)
{
	GnmColor *color;

	if (psi_layout == NULL)
		return;
	if (psi_layout->numberformat)
		set_format (style, psi_layout->numberformat);
	if (psi_layout->character == NULL)
		return;
	// Sanity limit; a zero, negative or absurd size would break rendering
	if (psi_layout->character->font_size > 0 &&
	    psi_layout->character->font_size <= 400)
		gnm_style_set_font_size (style, psi_layout->character->font_size);
	gnm_style_set_font_italic (style, psi_layout->character->italic?TRUE:FALSE);
	gnm_style_set_font_bold (style, psi_layout->character->bold?TRUE:FALSE);
	gnm_style_set_font_uline (style,
				  psi_layout->character->underline?TRUE:FALSE);
	gnm_style_set_font_strike (style,
				   psi_layout->character->strikethrough?TRUE:FALSE);
	if (psi_layout->character->font && psi_layout->character->font->name)
		gnm_style_set_font_name (style,
					 (const char *) psi_layout->character->font->name);
	if (psi_layout->character->color) {
		color = get_color (psi_layout->character->color);
		if (color)
			gnm_style_set_font_color (style, color);
	}
	/* TODO: Character level layouts: super_sub */
	/* TODO: Paragraph level layouts: all */
	/* TODO: Background color: add transparant if white */
#if 0
	color = get_color (psi_layout->paragraph->back_color);
	if (color) {
		gnm_style_set_back_color (style, color);
		gnm_style_set_pattern_color (style, color);
		/* TODO: Replace 24 with some symbol */
		gnm_style_set_pattern (style, 1);
	}
#endif
}


static void
set_style (Sheet *sheet, int row, int col,
	   const psiconv_sheet_cell_layout psi_layout,
	   const GnmStyle *default_style)
{
	GnmStyle *style = gnm_style_dup (default_style);
	if (!style)
		return;
	set_layout (style, psi_layout);
	sheet_style_set_pos (sheet, col, row, style);
}

static GnmValue *
value_new_from_psi_cell (const psiconv_sheet_cell psi_cell)
{
	switch (psi_cell->type) {
	case psiconv_cell_int:
		return value_new_int (psi_cell->data.dat_int);
	case psiconv_cell_float:
		return value_new_float (psi_cell->data.dat_float);
	case psiconv_cell_string:
		return psi_new_string (psi_cell->data.dat_string);
	case psiconv_cell_bool:
		return value_new_bool (psi_cell->data.dat_bool);
	case psiconv_cell_blank:
		return value_new_empty ();
	case psiconv_cell_error:
		/* TODO: value_new_error */
		return value_new_empty ();
	default:
		/* TODO: value_new_error */
		return value_new_empty ();
	}
	return NULL;
}

// Build a cell reference with separate absolute/relative flags for the row
// and the column.  (This helper was used but never defined, so any formula
// containing a reference failed to compile and link.)
static GnmCellRef *
p_cellref_init (GnmCellRef *ref, int row, gboolean row_abs,
		int col, gboolean col_abs)
{
	gnm_cellref_init (ref, NULL, col, row, TRUE);
	ref->row_relative = !row_abs;
	ref->col_relative = !col_abs;
	return ref;
}

// Formulas nest arbitrarily deep in a hostile file; do not recurse forever
#define PSI_MAX_FORMULA_DEPTH 100

// The operand list may be missing, and psiconv_list_get does not allow NULL
static psiconv_formula
psi_operand (const psiconv_formula psi_formula, psiconv_u32 n)
{
	if (psi_formula->data.fun_operands == NULL)
		return NULL;
	return psiconv_list_get (psi_formula->data.fun_operands, n);
}

static GnmExpr const *
parse_subexpr (const psiconv_formula psi_formula, int depth)
{
	int nrargs=0; /* -1 for variable */
	int kind=-1; /* 0 for dat, 1 for operator, 2 for formula, 3 for special,
	               -1 for unknown */
	psiconv_formula psi_form1,psi_form2;
	GnmExpr const *expr1=NULL,*expr2=NULL;

	if (depth > PSI_MAX_FORMULA_DEPTH)
		return NULL;

	switch (psi_formula->type) {
		/* Translates values */
		case psiconv_formula_dat_float:
		case psiconv_formula_dat_int:
		case psiconv_formula_dat_string:
		case psiconv_formula_dat_cellblock:
		case psiconv_formula_dat_vcellblock:
			nrargs = 0;
			kind = 0;
			break;
		/* Translates to binary operators */
		case psiconv_formula_op_lt:
		case psiconv_formula_op_le:
		case psiconv_formula_op_gt:
		case psiconv_formula_op_ge:
		case psiconv_formula_op_ne:
		case psiconv_formula_op_eq:
		case psiconv_formula_op_add:
		case psiconv_formula_op_sub:
		case psiconv_formula_op_mul:
		case psiconv_formula_op_div:
	/*	case psiconv_formula_op_pow: */
	/*	case psiconv_formula_op_and: */
	/*	case psiconv_formula_op_or:  */
	/*	case psiconv_formula_op_con: */
			nrargs = 2;
			kind = 1;
			break;
		/* Translates to unary operators */
		case psiconv_formula_op_pos:
		case psiconv_formula_op_neg:
		case psiconv_formula_op_not:
			nrargs = 1;
			kind = 1;
			break;
		/* Specially handled */
		case psiconv_formula_dat_cellref:
		case psiconv_formula_op_bra:
			nrargs = 1;
			kind = 3;
			break;
		/* Should never happen; caught by the default */
	/*	case psiconv_formula_mark_eof:   */
	/*	case psiconv_formula_mark_opsep: */
	/*	case psiconv_formula_mark_opend: */
		default:
			kind = -1;
			break;
	}

	if (kind == -1) {
		/* Unknown value */
		return NULL;
	} else if (kind == 0) {
		/* Handling data */
		GnmValue *v = NULL;
		switch (psi_formula->type) {
		case psiconv_formula_dat_float:
			v = value_new_float (psi_formula->data.dat_float);
			break;
		case psiconv_formula_dat_int:
			v = value_new_int (psi_formula->data.dat_int);
			break;
		case psiconv_formula_dat_string:
			v = psi_new_string (psi_formula->data.dat_string);
			break;
		case psiconv_formula_dat_cellblock: {
			GnmCellRef cr1, cr2;

			p_cellref_init (&cr1,
				psi_formula->data.dat_cellblock.first.row.offset,
				psi_formula->data.dat_cellblock.first.row.absolute,
				psi_formula->data.dat_cellblock.first.column.offset,
				psi_formula->data.dat_cellblock.first.column.absolute);
			p_cellref_init (&cr2,
				psi_formula->data.dat_cellblock.last.row.offset,
				psi_formula->data.dat_cellblock.last.row.absolute,
				psi_formula->data.dat_cellblock.last.column.offset,
				psi_formula->data.dat_cellblock.last.column.absolute);

			v = value_new_cellrange (&cr1, &cr2, 1, 1);
			break;
		}
		default:
			break;
		}
		if (!v)
			return NULL;
		return gnm_expr_new_constant (v);
	} else if (kind == 1) {
		/* Handling the operators */
		if (nrargs >= 1) {
			if (!(psi_form1 = psi_operand (psi_formula, 0)))
				return NULL;
			if (!(expr1 = parse_subexpr (psi_form1, depth + 1)))
				return NULL;
		}
		if (nrargs >= 2) {
			if (!(psi_form2 = psi_operand (psi_formula, 1))) {
				gnm_expr_free (expr1);
				return NULL;
			}
			if (!(expr2 = parse_subexpr (psi_form2, depth + 1))) {
				gnm_expr_free (expr1);
				return NULL;
			}
		}
		switch (psi_formula->type) {
		case psiconv_formula_op_lt:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_LT, expr2);
		case psiconv_formula_op_le:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_LTE, expr2);
		case psiconv_formula_op_gt:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_GT, expr2);
		case psiconv_formula_op_ge:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_GTE, expr2);
		case psiconv_formula_op_ne:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_NOT_EQUAL, expr2);
		case psiconv_formula_op_eq:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_EQUAL, expr2);
		case psiconv_formula_op_add:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_ADD, expr2);
		case psiconv_formula_op_sub:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_SUB, expr2);
		case psiconv_formula_op_mul:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_MULT, expr2);
		case psiconv_formula_op_div:
			return gnm_expr_new_binary (expr1, GNM_EXPR_OP_DIV, expr2);
		case psiconv_formula_op_pos:
			return gnm_expr_new_unary (GNM_EXPR_OP_UNARY_PLUS, expr1);
		case psiconv_formula_op_neg:
			return gnm_expr_new_unary (GNM_EXPR_OP_UNARY_NEG, expr1);
		default:
			// Unary operators with no translation (NOT) have no expr2
			if (expr1)
				gnm_expr_free (expr1);
			if (expr2)
				gnm_expr_free (expr2);
			return NULL;
		}
	} else if (kind == 3) {
		switch (psi_formula->type) {
		case psiconv_formula_dat_cellref: {
			GnmCellRef cr;
			return gnm_expr_new_cellref (p_cellref_init (&cr,
				psi_formula->data.dat_cellref.row.offset,
			        psi_formula->data.dat_cellref.row.absolute,
			        psi_formula->data.dat_cellref.column.offset,
			        psi_formula->data.dat_cellref.column.absolute));
		}

		case psiconv_formula_op_bra:
			if (!(psi_form1 = psi_operand (psi_formula, 0)))
				return NULL;
			return parse_subexpr (psi_form1, depth + 1);
		default:
			break;
		}
	}

	return NULL;
}

static GnmExprTop const *
expr_new_from_formula (const psiconv_sheet_cell psi_cell,
		       const psiconv_formula_list psi_formulas)
{
	psiconv_formula formula = psiconv_get_formula (psi_formulas, psi_cell->ref_formula);

	if (NULL != formula) {
		GnmExpr const *expr = parse_subexpr (formula, 0);
		if (NULL != expr)
			return gnm_expr_top_new	(expr);
	}

	return NULL;
}

static void
add_cell (Sheet *sheet, const psiconv_sheet_cell psi_cell,
	  const psiconv_formula_list psi_formulas, const GnmStyle * default_style)
{
	GnmCell *cell;
	GnmValue *val;
	GnmExprTop const *expr = NULL;

	// Position comes from the file, and is unsigned
	if (psi_cell->column >= (psiconv_u32) gnm_sheet_get_max_cols (sheet) ||
	    psi_cell->row >= (psiconv_u32) gnm_sheet_get_max_rows (sheet))
		return;

	cell = sheet_cell_fetch (sheet, psi_cell->column, psi_cell->row);
	if (!cell)
		return;

	val = value_new_from_psi_cell (psi_cell);

	if (psi_cell->calculated)
		expr = expr_new_from_formula (psi_cell, psi_formulas);

	if (expr != NULL) {
		/* TODO : is there a notion of parse format ?
		 * How does it store a user entered date ?
		 */
		if (val != NULL)
			gnm_cell_set_expr_and_value (cell, expr, val, TRUE);
		else
			gnm_cell_set_expr (cell, expr);
	} else if (val != NULL) {
		/* TODO : is there a notion of parse format ?
		 * How does it store a user entered date ?
		 */
		gnm_cell_set_value (cell, val);
	} else {
		/* TODO : send this warning to iocontext with details of
		 * which sheet and cell.
		 */
		g_warning ("Cell with no value or expression ?");
	}
	gnm_expr_top_unref (expr);

	/* TODO: Perhaps this must be moved above set_format */
	set_style (sheet, psi_cell->row, psi_cell->column, psi_cell->layout,
		   default_style);
}

static void
add_cells (Sheet *sheet, const psiconv_sheet_cell_list psi_cells,
	   const psiconv_formula_list psi_formulas,
	   const GnmStyle *default_style)
{
	psiconv_u32 i;
	psiconv_sheet_cell psi_cell;

	if (psi_cells == NULL)
		return;

	/* psiconv_lists are actually arrays, so this isn't inefficient. */
	for (i = 0; i < psiconv_list_length (psi_cells); i++) {
		/* If psiconv_list_get fails, something is very wrong... */
		if ((psi_cell = psiconv_list_get(psi_cells,i)))
			add_cell (sheet, psi_cell, psi_formulas, default_style);
	}
}

static double
cm2pts (double len_cm)
{
	return len_cm / 2.54 * 72.;
}

static void
set_row_heights (Sheet *sheet, psiconv_sheet_grid_size_list heights)
{
	psiconv_u32 i;
	psiconv_sheet_grid_size psi_height;

	for (i = 0; i < psiconv_list_length (heights); i++) {
		if ((psi_height = psiconv_list_get (heights, i)) &&
		    psi_height->line_number < (psiconv_u32) gnm_sheet_get_max_rows (sheet) &&
		    psi_size_ok (psi_height->size))
			sheet_row_set_size_pts
				(sheet, psi_height->line_number,
				 cm2pts (psi_height->size), TRUE);
	}
}

static void
set_col_widths (Sheet *sheet, psiconv_sheet_grid_size_list widths)
{
	psiconv_u32 i;
	psiconv_sheet_grid_size psi_width;

	for (i = 0; i < psiconv_list_length (widths); i++) {
		if ((psi_width = psiconv_list_get (widths, i)) &&
		    psi_width->line_number < (psiconv_u32) gnm_sheet_get_max_cols (sheet) &&
		    psi_size_ok (psi_width->size))
			sheet_col_set_size_pts
				(sheet, psi_width->line_number,
				 cm2pts (psi_width->size), TRUE);
	}
}

static void
add_worksheet (Workbook *wb, psiconv_sheet_worksheet psi_worksheet,int nr,
	       psiconv_formula_list psi_formulas)
{
	Sheet *sheet;
	char *sheet_name;
	GnmStyle *default_style;
	psiconv_sheet_grid_section grid;

	sheet_name = g_strdup_printf (_("Sheet%d"),nr);
	sheet = sheet_new (wb, sheet_name, 256, 65536);
	g_free (sheet_name);
	if (!sheet)
		return;

	/* Default layout */
	default_style = gnm_style_new_default ();
	if (!default_style) {
		g_object_unref (sheet);
		return;
	}
	set_layout (default_style, psi_worksheet->default_layout);

	/* TODO: Add show_zeros */
	grid = psi_worksheet->grid;
	if (grid) {
		if (psi_size_ok (grid->default_row_height))
			sheet_row_set_default_size_pts
				(sheet, cm2pts (grid->default_row_height));
		if (psi_size_ok (grid->default_column_width))
			sheet_col_set_default_size_pts
				(sheet, cm2pts (grid->default_column_width));
		if (grid->row_heights)
			set_row_heights (sheet, grid->row_heights);
		if (grid->column_heights)
			set_col_widths (sheet, grid->column_heights);
	}
	add_cells (sheet, psi_worksheet->cells, psi_formulas, default_style);

	/* TODO: What about the NULL? */
	sheet_flag_recompute_spans (sheet);
	workbook_sheet_attach (wb, sheet);
	gnm_style_unref (default_style);
}

static void
add_workbook (Workbook *wb, psiconv_sheet_workbook_section psi_workbook)
{
	psiconv_u32 i;
	psiconv_sheet_worksheet psi_worksheet;

	if (psi_workbook == NULL || psi_workbook->worksheets == NULL)
		return;

	/* TODO: Perhaps add formulas and share them? */
	for (i = 0; i < psiconv_list_length (psi_workbook->worksheets); i++) {
		/* If psiconv_list_get fails, something is very wrong... */
		if ((psi_worksheet = psiconv_list_get
		                                 (psi_workbook->worksheets,i)))
			add_worksheet (wb, psi_worksheet, i,
				       psi_workbook->formulas);
	}

	workbook_queue_all_recalc (wb);
}

static void
add_sheetfile (Workbook *wb, psiconv_sheet_f psi_file)
{
	/* TODO: Add page_sec */
	/* TODO: Add status_sec */
	add_workbook (wb, psi_file->workbook_sec);
}


static psiconv_buffer
psiconv_stream_to_buffer (GsfInput *input, int maxlen)
{
	psiconv_buffer buf;
	gsf_off_t size;
	int len;

	if (!input)
		return NULL;
	if ((buf = psiconv_buffer_new ()) == NULL)
		return NULL;
	if (gsf_input_seek (input, 0, G_SEEK_SET) == TRUE) {
		psiconv_buffer_free (buf);
		return NULL;
	}

	size = gsf_input_size (input);
	if (maxlen > 0 && size > maxlen)
		size = maxlen;
	for (; size > 0 ; size -= len) {
		guint8 const *chunk;
		int   i;

		len = MIN (4096, size);
		chunk = gsf_input_read (input, len, NULL);
		if (chunk == NULL) {
			// Short read; do not pretend to have the whole file
			psiconv_buffer_free (buf);
			return NULL;
		}
		for (i = 0; i<len; i++) {
			if (psiconv_buffer_add (buf, chunk[i]) != 0) {
				psiconv_buffer_free (buf);
				return NULL;
			}
		}
	}

	return buf;
}

void
psiconv_read (GOIOContext *io_context, Workbook *wb, GsfInput *input)
{
	psiconv_buffer buf ;
	psiconv_config config   = NULL;
	psiconv_file   psi_file = NULL;

	if ((buf = psiconv_stream_to_buffer (input, -1)) == NULL) {
		go_io_error_info_set (io_context,
		                            go_error_info_new_str (_("Error while reading psiconv file.")));
		goto out;
	}

	if ((config = psiconv_config_default ()) == NULL) {
		go_io_error_info_set (io_context,
		                            go_error_info_new_str (_("Error while reading psiconv file.")));
		goto out;
	}
	config->verbosity = PSICONV_VERB_ERROR;
	psiconv_config_read (NULL,&config);
	if (psiconv_parse (config, buf, &psi_file) != 0) {
		psi_file = NULL;
		go_io_error_info_set (io_context,
		                            go_error_info_new_str (_("Error while parsing Psion file.")));
		goto out;
	}

	if (psi_file->type == psiconv_sheet_file) {
		if (psi_file->file)
			add_sheetfile (wb, psi_file->file);
		// The loader treats a workbook without sheets as a user cancel
		if (workbook_sheet_count (wb) == 0)
			go_io_error_info_set (io_context,
					      go_error_info_new_str (_("This Psion file contains no worksheets.")));
	} else
		go_io_error_info_set (io_context,
				      go_error_info_new_str (_("This Psion file is not a Sheet file.")));


out:
	if (config)
		psiconv_config_free (config);
	if (buf)
		psiconv_buffer_free (buf);
	if (psi_file)
		psiconv_free_file (psi_file);
}

gboolean
psiconv_read_header (GsfInput *input)
{
	gboolean res = FALSE;
	psiconv_buffer buf = NULL;
	psiconv_config config;

	if ((config = psiconv_config_default ()) == NULL)
		goto out;
	config->verbosity = PSICONV_VERB_FATAL;
	psiconv_config_read (NULL, &config);

	if ((buf = psiconv_stream_to_buffer (input, 1024)) == NULL)
		goto out;

	if (psiconv_file_type (config, buf,NULL,NULL) == psiconv_sheet_file)
		res = TRUE;

out:
	if (config)
		psiconv_config_free (config);
	if (buf)
		psiconv_buffer_free (buf);
	return res;
}
