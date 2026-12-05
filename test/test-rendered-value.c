/*
 * test-rendered-value.c: Tests for the Gnumeric rendered-value API.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /rendered-value/.
 * They are run by test/t2103-rendered-value.pl.
 *
 * Layout requires a Pango context, but no display.  Width and height tests
 * only check that something was measured, not particular font metrics.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <rendered-value.h>
#include <cell.h>
#include <style.h>
#include <mstyle.h>
#include <style-color.h>
#include <sheet-style.h>
#include <parse-util.h>
#include <expr.h>
#include <position.h>
#include <workbook.h>
#include <sheet.h>
#include <value.h>
#include <ranges.h>
#include <cellspan.h>
#include <cell-draw.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	PangoContext *context;
} RvFixture;

static RvFixture *
fixture_new (void)
{
	RvFixture *f = g_new0 (RvFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f->context = gnm_pango_context_get ();

	return f;
}

static void
fixture_free (RvFixture *f)
{
	g_object_unref (f->context);
	g_object_unref (f->wb);
	g_free (f);
}

static Sheet *
fixture_add_sheet (RvFixture *f, char const *name)
{
	Sheet *sheet = workbook_sheet_add (f->wb, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	if (name)
		g_object_set (sheet, "name", name, NULL);
	return sheet;
}

static GnmCell *
fixture_cell (RvFixture *f, int col, int row, GnmValue *value)
{
	GnmCell *cell = sheet_cell_create (f->sheet, col, row);

	gnm_cell_assign_value (cell, value);
	return cell;
}

static GnmRenderedValue *
render (RvFixture *f, GnmCell *cell)
{
	GnmRenderedValue *rv =
		gnm_rendered_value_new (cell, f->context, TRUE, 1.0);

	g_assert_nonnull (rv);
	return rv;
}

static void
assert_rv_text (GnmRenderedValue *rv, char const *expected)
{
	char const *text = gnm_rendered_value_get_text (rv);

	if (strcmp (text, expected) != 0)
		g_test_message ("Rendered text is \"%s\", expected \"%s\".",
				text, expected);
	g_assert_cmpstr (text, ==, expected);
}

// -------------------------------------------------------------------------
// Text and layout
// -------------------------------------------------------------------------

static void
test_text (void)
{
	RvFixture *f = fixture_new ();
	GnmCell *cell;
	GnmRenderedValue *rv;

	// General-format numbers are right-aligned and may overflow.
	cell = fixture_cell (f, 0, 0, value_new_float (1234.5));
	rv = render (f, cell);
	assert_rv_text (rv, "1234.5");
	g_assert_cmpint (rv->rotation, ==, 0);
	g_assert (!rv->drawn);
	g_assert (!rv->hfilled);
	g_assert (!rv->vfilled);
	g_assert (!rv->noborders);
	g_assert (rv->might_overflow);
	g_assert (rv->variable_width);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_RIGHT);
	gnm_rendered_value_destroy (rv);

	cell = fixture_cell (f, 1, 0, value_new_float (42));
	rv = render (f, cell);
	assert_rv_text (rv, "42");
	g_assert (rv->might_overflow);
	gnm_rendered_value_destroy (rv);

	// Strings do not overflow and align left.
	cell = fixture_cell (f, 2, 0, value_new_string ("hello"));
	rv = render (f, cell);
	assert_rv_text (rv, "hello");
	g_assert (!rv->might_overflow);
	g_assert (!rv->variable_width);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	gnm_rendered_value_destroy (rv);

	// Booleans and errors are centred.
	cell = fixture_cell (f, 3, 0, value_new_bool (TRUE));
	rv = render (f, cell);
	assert_rv_text (rv, "TRUE");
	g_assert (!rv->might_overflow);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_CENTER);
	gnm_rendered_value_destroy (rv);

	cell = fixture_cell (f, 4, 0, value_new_error_std (NULL, GNM_ERROR_DIV0));
	rv = render (f, cell);
	assert_rv_text (rv, "#DIV/0!");
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_CENTER);
	gnm_rendered_value_destroy (rv);

	// Empty values render as nothing.
	cell = fixture_cell (f, 5, 0, value_new_empty ());
	rv = render (f, cell);
	assert_rv_text (rv, "");
	gnm_rendered_value_destroy (rv);

	// Non-empty text has a measured size in pixels.
	cell = fixture_cell (f, 6, 0, value_new_string ("hello"));
	rv = render (f, cell);
	{
		int width = gnm_rendered_value_get_width (rv);
		int height = gnm_rendered_value_get_height (rv);

		g_assert_cmpint (width, >, 0);
		g_assert_cmpint (height, >, 0);

		// Remeasuring does not change a settled layout.
		gnm_rendered_value_remeasure (rv);
		g_assert_cmpint (gnm_rendered_value_get_width (rv), ==, width);
		g_assert_cmpint (gnm_rendered_value_get_height (rv), ==, height);
	}
	gnm_rendered_value_destroy (rv);

	// Negative numbers keep their sign; the minus is the Unicode one.
	cell = fixture_cell (f, 7, 0, value_new_float (-42));
	rv = render (f, cell);
	assert_rv_text (rv, "\xe2\x88\x92" "42");
	gnm_rendered_value_destroy (rv);

	// A newline makes the layout taller.
	{
		int one_line;
		int two_lines;

		cell = fixture_cell (f, 8, 0, value_new_string ("hello"));
		rv = render (f, cell);
		one_line = gnm_rendered_value_get_height (rv);
		gnm_rendered_value_destroy (rv);

		cell = fixture_cell (f, 9, 0, value_new_string ("hello\nworld"));
		rv = render (f, cell);
		assert_rv_text (rv, "hello\nworld");
		two_lines = gnm_rendered_value_get_height (rv);
		gnm_rendered_value_destroy (rv);

		g_assert_cmpint (two_lines, >, one_line);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Formats
// -------------------------------------------------------------------------

static void
test_format (void)
{
	RvFixture *f = fixture_new ();
	GnmStyle *style;
	GnmCell *cell;
	GnmRenderedValue *rv;

	// An explicit number format is used for the text.
	cell = fixture_cell (f, 0, 0, value_new_float (3.14159));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0.00");
	sheet_style_apply_pos (f->sheet, 0, 0, style);
	rv = render (f, cell);
	assert_rv_text (rv, "3.14");
	gnm_rendered_value_destroy (rv);

	// In-range dates render normally.
	cell = fixture_cell (f, 4, 0, value_new_float (1));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "yyyy-mm-dd");
	sheet_style_apply_pos (f->sheet, 4, 0, style);
	rv = render (f, cell);
	g_assert (!rv->numeric_overflow);
	assert_rv_text (rv, "1900-01-01");
	gnm_rendered_value_destroy (rv);

	// Percentages.
	cell = fixture_cell (f, 5, 0, value_new_float (0.25));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0%");
	sheet_style_apply_pos (f->sheet, 5, 0, style);
	rv = render (f, cell);
	assert_rv_text (rv, "25%");
	gnm_rendered_value_destroy (rv);

	// Bigger percentages.
	cell = fixture_cell (f, 6, 0, value_new_float (1234.5));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0%");
	sheet_style_apply_pos (f->sheet, 6, 0, style);
	rv = render (f, cell);
	assert_rv_text (rv, "123450%");
	gnm_rendered_value_destroy (rv);

	// Rounding.  The values must not depend on go_dtoa's long-double
	// arithmetic; valgrind's long double is really a double.
	cell = fixture_cell (f, 7, 0, value_new_float (12.0625));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0%");
	sheet_style_apply_pos (f->sheet, 7, 0, style);
	rv = render (f, cell);
	assert_rv_text (rv, "1206%");
	gnm_rendered_value_destroy (rv);

	cell = fixture_cell (f, 8, 0, value_new_float (1234567.29));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "#,##0");
	sheet_style_apply_pos (f->sheet, 8, 0, style);
	rv = render (f, cell);
	assert_rv_text (rv, "1,234,567");
	gnm_rendered_value_destroy (rv);

	// Hidden zeros are not rendered at all.
	g_object_set (f->sheet, "display-zeros", FALSE, NULL);
	cell = fixture_cell (f, 1, 0, value_new_float (0));
	rv = render (f, cell);
	assert_rv_text (rv, "");
	g_assert (!rv->might_overflow);
	g_assert (!rv->variable_width);
	gnm_rendered_value_destroy (rv);
	g_object_set (f->sheet, "display-zeros", TRUE, NULL);

	// A displayed formula is shown as text, starting with '='.
	{
		GnmParsePos pp;
		GnmExprTop const *te;
		GnmCell *formula = sheet_cell_create (f->sheet, 2, 0);

		parse_pos_init_cell (&pp, formula);
		te = gnm_expr_parse_str ("1+2", &pp, GNM_EXPR_PARSE_DEFAULT,
					 gnm_conventions_default, NULL);
		g_assert_nonnull (te);
		gnm_cell_set_expr_and_value (formula, te, value_new_int (3),
					     TRUE);
		gnm_expr_top_unref (te);

		g_object_set (f->sheet, "display-formulas", TRUE, NULL);
		style = gnm_style_new ();
		gnm_style_set_wrap_text (style, TRUE);
		sheet_style_apply_pos (f->sheet, 2, 0, style);
		rv = render (f, formula);
		assert_rv_text (rv, "=1+2");
		g_assert (!rv->might_overflow);
		g_assert (rv->wrap_text);
		g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
		gnm_rendered_value_destroy (rv);
		g_object_set (f->sheet, "display-formulas", FALSE, NULL);
	}

	// A date format on an out-of-range value gives up.
	cell = fixture_cell (f, 3, 0, value_new_float (1e7));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "yyyy-mm-dd");
	sheet_style_apply_pos (f->sheet, 3, 0, style);
	rv = render (f, cell);
	g_assert (rv->numeric_overflow);
	assert_rv_text (rv, "");
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	gnm_rendered_value_destroy (rv);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Style
// -------------------------------------------------------------------------

static void
test_style (void)
{
	RvFixture *f = fixture_new ();
	GnmStyle *style;
	GnmCell *cell;
	GnmRenderedValue *rv;
	GOColor red_color;

	// The foreground colour comes from the cell style.
	cell = fixture_cell (f, 0, 0, value_new_string ("hello"));
	style = gnm_style_new ();
	{
		GnmColor *red = gnm_color_new_rgb8 (0xff, 0x00, 0x00);

		red_color = red->go_color;
		gnm_style_set_font_color (style, red);
	}
	sheet_style_apply_pos (f->sheet, 0, 0, style);
	rv = render (f, cell);
	g_assert_cmpuint (gnm_rendered_value_get_color (rv), ==, red_color);
	gnm_rendered_value_destroy (rv);

	// Wrapping only applies to strings, not numbers.
	style = gnm_style_new ();
	gnm_style_set_wrap_text (style, TRUE);
	sheet_style_apply_pos (f->sheet, 0, 0, style);
	rv = render (f, cell);
	g_assert (rv->wrap_text);
	gnm_rendered_value_destroy (rv);

	cell = fixture_cell (f, 1, 0, value_new_float (1));
	style = gnm_style_new ();
	gnm_style_set_wrap_text (style, TRUE);
	sheet_style_apply_pos (f->sheet, 1, 0, style);
	rv = render (f, cell);
	g_assert (!rv->wrap_text);
	gnm_rendered_value_destroy (rv);

	// Rotated text is measured through the rotation and gets no
	// border-offset treatment.
	style = gnm_style_new ();
	gnm_style_set_rotation (style, 90);
	sheet_style_apply_pos (f->sheet, 1, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->rotation, ==, 90);
	g_assert (rv->noborders);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	g_assert_cmpint (gnm_rendered_value_get_width (rv), >, 0);
	g_assert_cmpint (gnm_rendered_value_get_height (rv), >, 0);
	gnm_rendered_value_destroy (rv);

	// A diagonal rotation is measured through the rotation.
	style = gnm_style_new ();
	gnm_style_set_rotation (style, 45);
	sheet_style_apply_pos (f->sheet, 1, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->rotation, ==, 45);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	g_assert_cmpint (gnm_rendered_value_get_width (rv), >, 0);
	g_assert_cmpint (gnm_rendered_value_get_height (rv), >, 0);
	gnm_rendered_value_destroy (rv);

	// The other direction takes the mirrored code path.
	style = gnm_style_new ();
	gnm_style_set_rotation (style, -45);
	sheet_style_apply_pos (f->sheet, 1, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->rotation, ==, -45);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_RIGHT);
	g_assert_cmpint (gnm_rendered_value_get_width (rv), >, 0);
	g_assert_cmpint (gnm_rendered_value_get_height (rv), >, 0);
	gnm_rendered_value_destroy (rv);

	// Exactly 180 degrees is a pure mirroring; this used to divide
	// by sin(180 degrees) and produce garbage.
	{
		GnmRenderedRotatedValue const *rrv;
		int width, height;

		cell = fixture_cell (f, 2, 0, value_new_string ("hello"));
		rv = render (f, cell);
		width = gnm_rendered_value_get_width (rv);
		height = gnm_rendered_value_get_height (rv);
		g_assert_cmpint (width, >, 0);
		g_assert_cmpint (height, >, 0);
		gnm_rendered_value_destroy (rv);

		style = gnm_style_new ();
		gnm_style_set_rotation (style, 180);
		sheet_style_apply_pos (f->sheet, 2, 0, style);
		rv = render (f, cell);
		rrv = (GnmRenderedRotatedValue const *)rv;
		g_assert_cmpint (rv->rotation, ==, 180);
		g_assert_cmpint (rrv->linecount, ==, 1);
		g_assert_nonnull (rrv->lines);
		g_assert_cmpint (gnm_rendered_value_get_width (rv), ==, width);
		g_assert_cmpint (gnm_rendered_value_get_height (rv), ==, height);
		// The mirrored line stays inside the box.
		g_assert_cmpint (rrv->lines[0].dx, >=, 0);
		g_assert_cmpint (rrv->lines[0].dy, >=, 0);
		g_assert_cmpint (rrv->lines[0].dx, <=,
				 rv->layout_natural_width);
		g_assert_cmpint (rrv->lines[0].dy, <=,
				 rv->layout_natural_height);
		gnm_rendered_value_destroy (rv);

		// -180 is the same mirroring.
		style = gnm_style_new ();
		gnm_style_set_rotation (style, -180);
		sheet_style_apply_pos (f->sheet, 2, 0, style);
		rv = render (f, cell);
		rrv = (GnmRenderedRotatedValue const *)rv;
		g_assert_cmpint (gnm_rendered_value_get_width (rv), ==, width);
		g_assert_cmpint (gnm_rendered_value_get_height (rv), ==, height);
		g_assert_cmpint (rrv->lines[0].dx, >=, 0);
		g_assert_cmpint (rrv->lines[0].dy, >=, 0);
		gnm_rendered_value_destroy (rv);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Alignment
// -------------------------------------------------------------------------

static void
test_alignment (void)
{
	RvFixture *f = fixture_new ();
	GnmStyle *style;
	GnmCell *cell;
	GnmRenderedValue *rv;

	// Left alignment puts an indent on the left.
	cell = fixture_cell (f, 0, 0, value_new_string ("hello"));
	style = gnm_style_new ();
	gnm_style_set_align_h (style, GNM_HALIGN_LEFT);
	gnm_style_set_indent (style, 2);
	sheet_style_apply_pos (f->sheet, 0, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	g_assert_cmpint (rv->indent_left, >, 0);
	g_assert_cmpint (rv->indent_right, ==, 0);
	gnm_rendered_value_destroy (rv);

	// Right alignment puts an indent on the right.
	cell = fixture_cell (f, 1, 0, value_new_float (1));
	style = gnm_style_new ();
	gnm_style_set_align_h (style, GNM_HALIGN_RIGHT);
	gnm_style_set_indent (style, 2);
	sheet_style_apply_pos (f->sheet, 1, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_RIGHT);
	g_assert_cmpint (rv->indent_left, ==, 0);
	g_assert_cmpint (rv->indent_right, >, 0);
	gnm_rendered_value_destroy (rv);

	// The remaining horizontal alignments are passed through.
	{
		GnmHAlign const aligns[] = {
			GNM_HALIGN_CENTER,
			GNM_HALIGN_JUSTIFY,
			GNM_HALIGN_DISTRIBUTED,
			GNM_HALIGN_CENTER_ACROSS_SELECTION,
			GNM_HALIGN_FILL
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (aligns); i++) {
			cell = fixture_cell (f, 2, i, value_new_string ("hi"));
			style = gnm_style_new ();
			gnm_style_set_align_h (style, aligns[i]);
			sheet_style_apply_pos (f->sheet, 2, i, style);
			rv = render (f, cell);
			g_assert_cmpint (rv->effective_halign, ==, aligns[i]);
			g_assert (rv->variable_width ==
				  (aligns[i] == GNM_HALIGN_FILL));
			gnm_rendered_value_destroy (rv);
		}
	}

	// General alignment flips for right-to-left text...
	cell = fixture_cell (f, 3, 0,
			     value_new_string ("\xd7\x90\xd7\x91\xd7\x92"));
	rv = render (f, cell);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_RIGHT);
	gnm_rendered_value_destroy (rv);

	// ... but an explicit alignment is left alone.
	style = gnm_style_new ();
	gnm_style_set_align_h (style, GNM_HALIGN_LEFT);
	sheet_style_apply_pos (f->sheet, 3, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->effective_halign, ==, GNM_HALIGN_LEFT);
	gnm_rendered_value_destroy (rv);

	// Vertical alignment is carried through.
	{
		GnmVAlign const valigns[] = {
			GNM_VALIGN_TOP,
			GNM_VALIGN_CENTER,
			GNM_VALIGN_BOTTOM
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (valigns); i++) {
			cell = fixture_cell (f, 4, i, value_new_string ("hi"));
			style = gnm_style_new ();
			gnm_style_set_align_v (style, valigns[i]);
			sheet_style_apply_pos (f->sheet, 4, i, style);
			rv = render (f, cell);
			g_assert_cmpint (rv->effective_valign, ==, valigns[i]);
			gnm_rendered_value_destroy (rv);
		}
	}

	// A negative indent is nonsense and must not wrap around.
	cell = fixture_cell (f, 5, 0, value_new_string ("hello"));
	style = gnm_style_new ();
	gnm_style_set_align_h (style, GNM_HALIGN_LEFT);
	gnm_style_set_indent (style, -1);
	sheet_style_apply_pos (f->sheet, 5, 0, style);
	rv = render (f, cell);
	g_assert_cmpint (rv->indent_left, ==, 0);
	g_assert_cmpint (rv->indent_right, ==, 0);
	gnm_rendered_value_destroy (rv);

	fixture_free (f);
}

static void
test_null (void)
{
	RvFixture *f = fixture_new ();
	GnmCell *cell;
	int col1, col2;

	// NULL is tolerated by the destructor and the colour getter.
	gnm_rendered_value_destroy (NULL);
	g_assert_cmpuint (gnm_rendered_value_get_color (NULL), ==,
			  GO_COLOR_BLACK);

	// A cell without a value cannot be rendered.
	cell = sheet_cell_create (f->sheet, 0, 0);
	gnm_cell_cleanout (cell);

	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*cell->value*");
	g_assert_null (gnm_cell_render_value (cell, TRUE));
	g_test_assert_expected_messages ();

	// Nothing is cached for it...
	g_assert_null (gnm_cell_get_rendered_value (cell));

	// ...the colour getter degrades...
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*cell->value*");
	g_assert_cmpuint (gnm_cell_get_render_color (cell), ==,
			  GO_COLOR_BLACK);
	g_test_assert_expected_messages ();

	// ...and spanning falls back to a single column.
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*cell->value*");
	cell_calc_span (cell, &col1, &col2);
	g_test_assert_expected_messages ();
	g_assert_cmpint (col1, ==, 0);
	g_assert_cmpint (col2, ==, 0);

	fixture_free (f);
}

static void
test_finish_layout (void)
{
	RvFixture *f = fixture_new ();
	GnmStyle *style;
	GnmCell *cell;
	GnmRenderedValue *old;
	GnmRenderedValue *rv;

	// A filler format makes the rendered value width-dependent.
	cell = fixture_cell (f, 0, 0, value_new_float (1.25));
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0.00* ");
	sheet_style_apply_pos (f->sheet, 0, 0, style);

	// Rendering, then finishing the layout, hands back the value
	// that actually got laid out.
	old = gnm_cell_render_value (cell, TRUE);
	g_assert_nonnull (old);
	g_assert (!old->drawn);

	rv = cell_finish_layout (cell, NULL, 80, FALSE);
	g_assert_nonnull (rv);
	g_assert (rv == gnm_cell_get_rendered_value (cell));
	g_assert (rv != old);	/* the filler forced a re-render */
	g_assert (rv->drawn);

	// A second call is a no-op.
	g_assert (cell_finish_layout (cell, NULL, 80, FALSE) == rv);

	// Column fitting goes through the same path.
	sheet_col_size_fit_pixels (f->sheet, 0, 0, 0, TRUE);
	g_assert_nonnull (gnm_cell_get_rendered_value (cell));

	// A cell without a value cannot be laid out.
	cell = sheet_cell_create (f->sheet, 1, 0);
	gnm_cell_cleanout (cell);
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*cell->value*");
	g_assert_null (cell_finish_layout (cell, NULL, 80, FALSE));
	g_test_assert_expected_messages ();

	fixture_free (f);
}

static void
test_col_fit_extra (void)
{
	RvFixture *f = fixture_new ();
	GnmCell *cell = fixture_cell (f, 0, 0, value_new_string ("hello"));
	int fit, tight;

	fit = sheet_col_size_fit_pixels (f->sheet, 0, 0, 0, FALSE);
	tight = gnm_cell_rendered_width (cell) +
		gnm_cell_rendered_offset (cell) +
		GNM_COL_MARGIN + GNM_COL_MARGIN + 1;

	// Fitting leaves a little extra room beyond the cell content.
	g_assert_cmpint (fit, >, tight);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// The rendered-value collection
// -------------------------------------------------------------------------

static void
test_collection (void)
{
	RvFixture *f = fixture_new ();
	Sheet *sheet2 = fixture_add_sheet (f, "Sheet2");
	GnmRenderedValueCollection *rvc;
	GnmCell *c1;
	GnmCell *c2;
	GnmCell *c3;
	GnmCell *other;
	GnmRenderedValue *rv;
	GnmRange range;

	c1 = fixture_cell (f, 0, 0, value_new_string ("one"));
	c2 = fixture_cell (f, 1, 0, value_new_string ("two"));
	c3 = fixture_cell (f, 2, 0, value_new_string ("three"));
	other = sheet_cell_create (sheet2, 0, 0);
	gnm_cell_assign_value (other, value_new_string ("other"));

	// A small cache so the capacity handling kicks in.
	rvc = gnm_rvc_new (f->context, 2);
	g_assert_null (gnm_rvc_query (rvc, c1));

	rv = render (f, c1);
	gnm_rvc_store (rvc, c1, rv);
	g_assert (gnm_rvc_query (rvc, c1) == rv);
	g_assert_null (gnm_rvc_query (rvc, c2));

	// Storing again replaces and frees the old value.
	rv = render (f, c1);
	gnm_rvc_store (rvc, c1, rv);
	g_assert (gnm_rvc_query (rvc, c1) == rv);

	gnm_rvc_remove (rvc, c1);
	g_assert_null (gnm_rvc_query (rvc, c1));

	// Filling past the size clears the cache before inserting.
	gnm_rvc_store (rvc, c1, render (f, c1));
	gnm_rvc_store (rvc, c2, render (f, c2));
	g_assert_nonnull (gnm_rvc_query (rvc, c1));
	rv = render (f, c3);
	gnm_rvc_store (rvc, c3, rv);
	g_assert_null (gnm_rvc_query (rvc, c1));
	g_assert_null (gnm_rvc_query (rvc, c2));
	g_assert (gnm_rvc_query (rvc, c3) == rv);
	gnm_rvc_free (rvc);

	// Range removal only touches matching cells on the sheet.
	rvc = gnm_rvc_new (f->context, 10);
	gnm_rvc_store (rvc, c1, render (f, c1));
	gnm_rvc_store (rvc, c2, render (f, c2));
	gnm_rvc_store (rvc, c3, render (f, c3));
	gnm_rvc_store (rvc, other, render (f, other));

	range_init (&range, 0, 0, 0, 0);
	gnm_rvc_remove_range (rvc, f->sheet, &range);
	g_assert_null (gnm_rvc_query (rvc, c1));
	g_assert_nonnull (gnm_rvc_query (rvc, c2));
	g_assert_nonnull (gnm_rvc_query (rvc, c3));
	g_assert_nonnull (gnm_rvc_query (rvc, other));

	// Removing from the other sheet does not touch this one.
	gnm_rvc_remove_range (rvc, sheet2, NULL);
	g_assert_null (gnm_rvc_query (rvc, other));
	g_assert_nonnull (gnm_rvc_query (rvc, c2));
	g_assert_nonnull (gnm_rvc_query (rvc, c3));

	// A NULL range removes everything on the sheet, but nothing else.
	gnm_rvc_remove_range (rvc, f->sheet, NULL);
	g_assert_null (gnm_rvc_query (rvc, c2));
	g_assert_null (gnm_rvc_query (rvc, c3));
	gnm_rvc_free (rvc);

	fixture_free (f);
}

// -------------------------------------------------------------------------

static void
register_rendered_value_tests (void)
{
	g_test_add_func ("/rendered-value/text", test_text);
	g_test_add_func ("/rendered-value/format", test_format);
	g_test_add_func ("/rendered-value/style", test_style);
	g_test_add_func ("/rendered-value/alignment", test_alignment);
	g_test_add_func ("/rendered-value/null", test_null);
	g_test_add_func ("/rendered-value/finish-layout", test_finish_layout);
	g_test_add_func ("/rendered-value/col-fit-extra", test_col_fit_extra);
	g_test_add_func ("/rendered-value/collection", test_collection);
}

int
main (int argc, char **argv)
{
	GOErrorInfo *errs = NULL;
	int res;
	GOCmdContext *ctxt;

	argv = (char **) gnm_pre_parse_init (argc, (char const **) argv);
	gnm_init ();

	g_test_init (&argc, &argv, NULL);

	ctxt = GO_CMD_CONTEXT (gnm_cmd_context_stderr_new ());
	gnm_plugins_init (ctxt);
	go_plugin_db_activate_plugin_list (go_plugins_get_available_plugins (),
					   &errs);
	if (errs != NULL)
		go_error_info_free (errs);

	register_rendered_value_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
