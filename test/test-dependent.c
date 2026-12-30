/*
 * test-dependent.c: Functional tests for dependency tracking (dependent.h).
 *
 * These check that the right things are recalculated or rewritten.  They
 * deliberately say nothing about time or memory use, and they avoid looking
 * inside the tracker so that they apply to any implementation of it.
 *
 * To add a test: write a function that takes a Fixture and add it to the
 * table at the bottom.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <gnumeric-conf.h>
#include <workbook.h>
#include <sheet.h>
#include <cell.h>
#include <value.h>
#include <numbers.h>
#include <ranges.h>
#include <string.h>
#include <stdlib.h>
#include <mstyle.h>
#include <sheet-style.h>
#include <style-color.h>
#include <style-conditions.h>
#include <expr.h>
#include <expr-name.h>
#include <parse-util.h>
#include <position.h>
#include <dependent.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet1, *sheet2;
	GOCmdContext *cc;
} Fixture;

static GOCmdContext *ctxt;

/* ---------------------------------------------------------------------- */
/* Helpers */

static GnmCell *
fetch (Sheet *sheet, char const *name)
{
	GnmCellPos pos;
	g_assert_true (cellpos_parse (name, gnm_sheet_get_size (sheet),
				      &pos, TRUE) != NULL);
	return sheet_cell_fetch (sheet, pos.col, pos.row);
}

static void
set (Sheet *sheet, char const *name, char const *text)
{
	sheet_cell_set_text (fetch (sheet, name), text, NULL);
}

/* The value must be that error, not a string that prints like one. */
static void
check_value_error (Sheet *sheet, char const *name, GnmStdError expected)
{
	GnmValue const *v = fetch (sheet, name)->value;

	if (!VALUE_IS_ERROR (v) || value_error_classify (v) != expected)
		g_test_message ("%s!%s is %s", sheet->name_unquoted, name,
				value_peek_string (v));
	g_assert_true (VALUE_IS_ERROR (v));
	g_assert_cmpint (value_error_classify (v), ==, expected);
}

/* The value must be a number, not a string that prints like one. */
static void
check_value_float (Sheet *sheet, char const *name, gnm_float expected)
{
	GnmValue const *v = fetch (sheet, name)->value;

	if (!VALUE_IS_FLOAT (v) || value_get_as_float (v) != expected)
		g_test_message ("%s!%s should be %" GNM_FORMAT_g,
				sheet->name_unquoted, name, expected);
	g_assert_true (VALUE_IS_FLOAT (v));
	g_assert_true (value_get_as_float (v) == expected);
}

static void
check_expr (Sheet *sheet, char const *name, char const *expected)
{
	GnmCell *cell = fetch (sheet, name);
	GnmParsePos pp;
	char *s;

	g_assert_true (gnm_cell_has_expr (cell));
	s = gnm_expr_top_as_string (cell->base.texpr,
				    parse_pos_init_cell (&pp, cell),
				    sheet_get_conventions (sheet));
	g_assert_cmpstr (s, ==, expected);
	g_free (s);
}

static gboolean
is_dirty (Sheet *sheet, char const *name)
{
	return gnm_cell_needs_recalc (fetch (sheet, name));
}

static GnmExprTop const *
parse (GnmParsePos const *pp, char const *str)
{
	GnmExprTop const *texpr = gnm_expr_parse_str
		(str, pp, GNM_EXPR_PARSE_DEFAULT,
		 sheet_get_conventions (pp->sheet), NULL);
	g_assert_nonnull (texpr);
	return texpr;
}

/*
 * Tests for known bugs are skipped unless GNM_TEST_KNOWN_BUGS is set.
 */
static gboolean
known_bug (char const *what)
{
	if (g_getenv ("GNM_TEST_KNOWN_BUGS"))
		return FALSE;
	g_test_skip (what);
	return TRUE;
}

static GnmExprTop const *
parse_in (Sheet *sheet, char const *str)
{
	GnmParsePos pp;
	return parse (parse_pos_init_sheet (&pp, sheet), str);
}

/* ---------------------------------------------------------------------- */
/* Tests */

static void
test_chain (Fixture *f)
{
	set (f->sheet1, "A1", "1");
	/* Enter the end of the chain first. */
	set (f->sheet1, "C1", "=B1*2");
	set (f->sheet1, "B1", "=A1+1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C1", 4);

	set (f->sheet1, "A1", "10");
	g_assert_true (is_dirty (f->sheet1, "B1"));
	g_assert_true (is_dirty (f->sheet1, "C1"));
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C1", 22);
	g_assert_false (is_dirty (f->sheet1, "C1"));
}

static void
test_range (Fixture *f)
{
	set (f->sheet1, "B1", "=SUM(A1:A100)");
	set (f->sheet1, "A1", "1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 1);

	/* A cell that did not exist when the formula was entered. */
	set (f->sheet1, "A100", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 3);
}

static void
test_other_sheet (Fixture *f)
{
	set (f->sheet1, "A1", "=Sheet2!A1+1");
	set (f->sheet2, "A1", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 6);
}

static void
test_name (Fixture *f)
{
	GnmParsePos pp;
	GnmNamedExpr *nexpr;

	parse_pos_init_sheet (&pp, f->sheet1);
	nexpr = expr_name_add (&pp, "Source", parse (&pp, "$A$1"), NULL, NULL);
	g_assert_nonnull (nexpr);

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "B1", "=Source*10");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 10);

	/* Redefining the name moves the dependency. */
	expr_name_set_expr (nexpr, parse (&pp, "$A$2"));
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 20);

	set (f->sheet1, "A2", "3");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 30);
}

static void
test_indirect (Fixture *f)
{
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "C1", "1");
	set (f->sheet1, "B1", "=INDIRECT(\"A\"&C1)");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 1);

	set (f->sheet1, "C1", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 2);

	/* A2 is now only a dynamic precedent. */
	set (f->sheet1, "A2", "7");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 7);
}

static void
test_insert_rows (Fixture *f)
{
	GOUndo *undo = NULL;

	set (f->sheet1, "A2", "1");
	set (f->sheet1, "A3", "2");
	set (f->sheet2, "A1", "=SUM(Sheet1!A2:A3)");
	workbook_recalc (f->wb);

	/* Insert one row between A2 and A3: the range grows. */
	g_assert_false (sheet_insert_rows (f->sheet1, 2, 1, &undo, f->cc));
	check_expr (f->sheet2, "A1", "sum(Sheet1!A2:A4)");
	set (f->sheet1, "A3", "10");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 13);

	g_assert_nonnull (undo);
	go_undo_undo (undo);
	g_object_unref (undo);
	check_expr (f->sheet2, "A1", "sum(Sheet1!A2:A3)");
	set (f->sheet1, "A3", "4");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 5);
}

static void
test_delete_sheet (Fixture *f)
{
	set (f->sheet2, "A1", "5");
	set (f->sheet1, "A1", "=Sheet2!A1");
	set (f->sheet1, "B1", "=A1+1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 6);

	workbook_sheet_delete (f->sheet2);
	f->sheet2 = NULL;
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "A1", GNM_ERROR_REF);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);
}

static void
test_clear (Fixture *f)
{
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "B1", "=SUM(A1:A2)");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 3);

	sheet_clear_region (f->sheet1, 0, 1, 0, 1,
			    CLEAR_VALUES | CLEAR_RECALC_DEPS, f->cc);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 1);
}

static void
test_whole_column (Fixture *f)
{
	set (f->sheet1, "B1", "=SUM(A:A)");
	set (f->sheet1, "A1", "1");
	/* Far enough down to be well away from the first cell. */
	set (f->sheet1, "A50000", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 3);
}

static void
test_delete_rows (Fixture *f)
{
	GOUndo *undo = NULL;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "A3", "4");
	set (f->sheet2, "A1", "=SUM(Sheet1!A1:A3)");
	set (f->sheet2, "A2", "=Sheet1!A2");
	workbook_recalc (f->wb);

	g_assert_false (sheet_delete_rows (f->sheet1, 1, 1, &undo, f->cc));
	workbook_recalc (f->wb);
	check_expr (f->sheet2, "A1", "sum(Sheet1!A1:A2)");
	check_value_float (f->sheet2, "A1", 5);
	check_value_error (f->sheet2, "A2", GNM_ERROR_REF);

	g_assert_nonnull (undo);
	go_undo_undo (undo);
	g_object_unref (undo);
	workbook_recalc (f->wb);
	check_expr (f->sheet2, "A1", "sum(Sheet1!A1:A3)");
	check_value_float (f->sheet2, "A1", 7);
	check_value_float (f->sheet2, "A2", 2);
}

static void
test_move_range (Fixture *f)
{
	GnmExprRelocateInfo rinfo;
	GOUndo *undo = NULL;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B1", "=A1+1");
	workbook_recalc (f->wb);

	/* Move A1 to C5. */
	parse_pos_init_sheet (&rinfo.pos, f->sheet1);
	range_init (&rinfo.origin, 0, 0, 0, 0);
	rinfo.origin_sheet = rinfo.target_sheet = f->sheet1;
	rinfo.col_offset = 2;
	rinfo.row_offset = 4;
	rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	sheet_move_range (&rinfo, &undo, f->cc);

	check_expr (f->sheet1, "B1", "C5+1");
	set (f->sheet1, "C5", "10");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 11);

	g_assert_nonnull (undo);
	go_undo_undo (undo);
	g_object_unref (undo);
	check_expr (f->sheet1, "B1", "A1+1");
	set (f->sheet1, "A1", "20");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 21);
}

static void
test_3d (Fixture *f)
{
	Sheet *sheet3 = workbook_sheet_add (f->wb, -1,
					    GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	Sheet *sheet4 = workbook_sheet_add (f->wb, -1,
					    GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);

	set (f->sheet2, "A1", "1");
	set (sheet3, "A1", "2");
	set (sheet4, "A1", "4");
	set (f->sheet1, "A1", "=SUM(Sheet2:Sheet3!A1)");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 3);

	set (sheet3, "A1", "8");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 9);

	/* Move Sheet4 inside the span. */
	workbook_sheet_move (sheet4, -1);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 13);

	set (sheet4, "A1", "16");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 25);
}

static void
test_array (Fixture *f)
{
	GnmParsePos pp;
	GnmRange r;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	parse_pos_init (&pp, f->wb, f->sheet1, 1, 0);
	gnm_cell_set_array_formula (f->sheet1, 1, 0, 1, 1,
				    parse (&pp, "A1:A2*10"));
	range_init (&r, 1, 0, 1, 1);
	sheet_region_queue_recalc (f->sheet1, &r);
	set (f->sheet1, "C1", "=B2+1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 10);
	check_value_float (f->sheet1, "C1", 21);

	set (f->sheet1, "A2", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B2", 50);
	check_value_float (f->sheet1, "C1", 51);
}

static void
test_cycle (Fixture *f)
{
	set (f->sheet1, "A1", "=B1+1");
	set (f->sheet1, "B1", "=A1+1");
	/* The values are not specified; finishing is what matters. */
	workbook_recalc (f->wb);
	g_assert_false (is_dirty (f->sheet1, "A1"));
	g_assert_false (is_dirty (f->sheet1, "B1"));
}

static void
test_iteration (Fixture *f)
{
	GnmValue const *v;

	/*
	 * A self-referencing cell only gets two iterations per recalc.  The
	 * inner evaluation clears DEPENDENT_NEEDS_RECALC, so the next pass
	 * does not re-enter the cycle.
	 */
	if (known_bug ("iteration stops early"))
		return;

	workbook_iteration_enabled (f->wb, TRUE);
	workbook_iteration_max_number (f->wb, 100);
	workbook_iteration_set_tolerance (f->wb, 1e-9);

	/* Converges to twice B1. */
	set (f->sheet1, "B1", "1");
	set (f->sheet1, "A1", "=A1/2+B1");
	workbook_recalc (f->wb);
	v = fetch (f->sheet1, "A1")->value;
	g_assert_true (VALUE_IS_FLOAT (v));
	g_assert_true (gnm_abs (value_get_as_float (v) - 2) < 1e-6);

	set (f->sheet1, "B1", "3");
	workbook_recalc (f->wb);
	v = fetch (f->sheet1, "A1")->value;
	g_assert_true (VALUE_IS_FLOAT (v));
	g_assert_true (gnm_abs (value_get_as_float (v) - 6) < 1e-6);
}

/* ---------------------------------------------------------------------- */
/*
 * B2:IU65534 is large, but touches no edge of a 256x65536 sheet, so it
 * cannot be handled as whole rows or whole columns.
 */

#define BIG "B2:IU65534"

static void
test_big_range (Fixture *f)
{
	/* Corners, and both sides of some likely internal boundaries. */
	static char const *const inside[] = {
		"B2", "IU2", "B65534", "IU65534",
		"B128", "B129", "DX1024", "DX1025", "C32768", "C32769"
	};
	static char const *const outside[] = {
		"A1", "B1", "IU1", "A2", "IV2", "A65534", "IV65534",
		"B65535", "IU65535", "IV65536"
	};
	unsigned ui;
	int sum = 0;

	set (f->sheet2, "A1", "=SUM(Sheet1!" BIG ")");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 0);

	for (ui = 0; ui < G_N_ELEMENTS (inside); ui++) {
		set (f->sheet1, inside[ui], "1");
		workbook_recalc (f->wb);
		check_value_float (f->sheet2, "A1", ++sum);
	}

	/* These may dirty the formula, but must not change its value. */
	for (ui = 0; ui < G_N_ELEMENTS (outside); ui++)
		set (f->sheet1, outside[ui], "1000");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", sum);

	for (ui = 0; ui < G_N_ELEMENTS (inside); ui++) {
		set (f->sheet1, inside[ui], "");
		workbook_recalc (f->wb);
		check_value_float (f->sheet2, "A1", --sum);
	}
}

static void
test_big_range_overlap (Fixture *f)
{
	set (f->sheet2, "A1", "=SUM(Sheet1!" BIG ")");
	set (f->sheet2, "A2", "=SUM(Sheet1!" BIG ")");
	set (f->sheet2, "A3", "=SUM(Sheet1!C3:IV65536)");
	set (f->sheet1, "C3", "1");
	workbook_recalc (f->wb);

	/* Removing one user of a range must not disturb the others. */
	set (f->sheet2, "A1", "0");
	set (f->sheet1, "C3", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 0);
	check_value_float (f->sheet2, "A2", 2);
	check_value_float (f->sheet2, "A3", 2);
}

static void
check_undo (GOUndo *undo)
{
	g_assert_nonnull (undo);
	go_undo_undo (undo);
	g_object_unref (undo);
}

static void
test_big_range_insdel (Fixture *f)
{
	GOUndo *undo = NULL;

	set (f->sheet2, "A1", "=SUM(Sheet1!" BIG ")");
	set (f->sheet1, "B2", "1");
	set (f->sheet1, "IU65534", "2");
	workbook_recalc (f->wb);

	g_assert_false (sheet_insert_rows (f->sheet1, 99, 1, &undo, f->cc));
	check_expr (f->sheet2, "A1", "sum(Sheet1!B2:IU65535)");
	set (f->sheet1, "C100", "4");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 7);
	check_undo (undo);
	workbook_recalc (f->wb);
	check_expr (f->sheet2, "A1", "sum(Sheet1!" BIG ")");
	check_value_float (f->sheet2, "A1", 3);

	undo = NULL;
	g_assert_false (sheet_delete_rows (f->sheet1, 1, 1, &undo, f->cc));
	workbook_recalc (f->wb);
	check_expr (f->sheet2, "A1", "sum(Sheet1!B2:IU65533)");
	check_value_float (f->sheet2, "A1", 2);
	check_undo (undo);
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 3);

	undo = NULL;
	g_assert_false (sheet_insert_cols (f->sheet1, 2, 1, &undo, f->cc));
	check_expr (f->sheet2, "A1", "sum(Sheet1!B2:IV65534)");
	set (f->sheet1, "C50000", "8");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 11);
	check_undo (undo);
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "A1", 3);
}

static void
test_big_range_resize (Fixture *f)
{
	GOUndo *undo;
	gboolean err = FALSE;

	set (f->sheet1, "A1", "=SUM(" BIG ")");
	set (f->sheet1, "B2", "1");
	workbook_recalc (f->wb);

	undo = gnm_sheet_resize (f->sheet1, 16384, 1048576, f->cc, &err);
	g_assert_false (err);
	set (f->sheet1, "IU65534", "2");
	set (f->sheet1, "B1000000", "1000");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 3);
	if (undo)
		g_object_unref (undo);
}

/* ---------------------------------------------------------------------- */
/*
 * Conditional formatting.  The condition switches the format to "0.00",
 * so the rendered text shows whether it holds.  Checking the text before
 * a change ensures that there is a cached rendering to invalidate.
 */

static void
add_condition (Sheet *sheet, char const *range, char const *cond_str)
{
	GnmStyle *style, *overlay;
	GnmStyleConditions *sc;
	GnmStyleCond *cond;
	GnmExprTop const *texpr;
	GnmParsePos pp;
	GnmRange r;

	g_assert_true (range_parse (&r, range, gnm_sheet_get_size (sheet)));

	overlay = gnm_style_new ();
	gnm_style_set_format_text (overlay, "0.00");

	/* Relative references are relative to the top-left of the range. */
	parse_pos_init (&pp, sheet->workbook, sheet, r.start.col, r.start.row);
	cond = gnm_style_cond_new (GNM_STYLE_COND_CUSTOM, sheet);
	gnm_style_cond_set_overlay (cond, overlay);
	texpr = parse (&pp, cond_str);
	gnm_style_cond_set_expr (cond, texpr, 0);
	gnm_expr_top_unref (texpr);
	gnm_style_unref (overlay);

	sc = gnm_style_conditions_new (sheet);
	gnm_style_conditions_insert (sc, cond, -1);
	gnm_style_cond_free (cond);

	style = gnm_style_new ();
	gnm_style_set_back_color (style, gnm_color_new_rgb8 (0xff, 0, 0));
	gnm_style_set_pattern (style, 1);
	gnm_style_set_conditions (style, sc);
	sheet_style_apply_range (sheet, &r, style);
}

static void
check_text (Sheet *sheet, char const *name, char const *expected)
{
	char *s = gnm_cell_get_rendered_text (fetch (sheet, name));

	if (g_strcmp0 (s, expected) != 0)
		g_test_message ("%s!%s", sheet->name_unquoted, name);
	g_assert_cmpstr (s, ==, expected);
	g_free (s);
}

/* Move @range of @sheet by the given offsets. */
static void
move (Fixture *f, Sheet *sheet, char const *range, Sheet *target,
      int dcol, int drow, GOUndo **pundo)
{
	GnmExprRelocateInfo rinfo;

	parse_pos_init_sheet (&rinfo.pos, sheet);
	g_assert_true (range_parse (&rinfo.origin, range,
				    gnm_sheet_get_size (sheet)));
	rinfo.origin_sheet = sheet;
	rinfo.target_sheet = target;
	rinfo.col_offset = dcol;
	rinfo.row_offset = drow;
	rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	sheet_move_range (&rinfo, pundo, f->cc);
}

/* Undo a move the way the command does: move back, then restore. */
static void
check_undo_move (Fixture *f, Sheet *sheet, char const *range, Sheet *target,
		 int dcol, int drow, GOUndo *undo)
{
	GnmExprRelocateInfo rinfo;

	parse_pos_init_sheet (&rinfo.pos, target);
	g_assert_true (range_parse (&rinfo.origin, range,
				    gnm_sheet_get_size (sheet)));
	rinfo.origin.start.col += dcol;
	rinfo.origin.end.col += dcol;
	rinfo.origin.start.row += drow;
	rinfo.origin.end.row += drow;
	rinfo.origin_sheet = target;
	rinfo.target_sheet = sheet;
	rinfo.col_offset = -dcol;
	rinfo.row_offset = -drow;
	rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	sheet_move_range (&rinfo, NULL, f->cc);
	if (undo) {
		go_undo_undo (undo);
		g_object_unref (undo);
	}
}

/*
 * Assert that the condition on @name is driven by @input: the format must
 * turn on and off with it.  @input is left empty.
 */
static void
check_cond_reads (Fixture *f, Sheet *sheet, char const *name,
		  Sheet *isheet, char const *input)
{
	set (sheet, name, "1");
	set (isheet, input, "0");
	workbook_recalc (f->wb);
	check_text (sheet, name, "1");

	set (isheet, input, "1");
	workbook_recalc (f->wb);
	check_text (sheet, name, "1.00");

	set (isheet, input, "");
	workbook_recalc (f->wb);
}

static void
test_cond_absolute (Fixture *f)
{
	set (f->sheet1, "C3", "1");
	set (f->sheet1, "C5", "1");
	add_condition (f->sheet1, "C3:C5", "$A$1>0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");
	check_text (f->sheet1, "C5", "1");

	set (f->sheet1, "A1", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1.00");
	check_text (f->sheet1, "C5", "1.00");

	set (f->sheet1, "A1", "0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");
}

static void
test_cond_relative (Fixture *f)
{
	set (f->sheet1, "C3", "1");
	set (f->sheet1, "C4", "1");
	add_condition (f->sheet1, "C3:C4", "A3>0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C4", "1");

	set (f->sheet1, "A4", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");
	check_text (f->sheet1, "C4", "1.00");
}

static void
test_cond_mixed (Fixture *f)
{
	/* Row relative, then column relative. */
	set (f->sheet1, "C3", "1");
	set (f->sheet1, "C4", "1");
	set (f->sheet1, "D3", "1");
	add_condition (f->sheet1, "C3:C4", "$A3>0");
	add_condition (f->sheet1, "D3", "D$1>0");
	add_condition (f->sheet1, "E3:F3", "E$2>0");
	set (f->sheet1, "F3", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C4", "1");
	check_text (f->sheet1, "D3", "1");
	check_text (f->sheet1, "F3", "1");

	set (f->sheet1, "A4", "1");
	set (f->sheet1, "D1", "1");
	set (f->sheet1, "F2", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C4", "1.00");
	check_text (f->sheet1, "D3", "1.00");
	check_text (f->sheet1, "F3", "1.00");
}

static void
test_cond_other_sheet (Fixture *f)
{
	set (f->sheet1, "C3", "1");
	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");

	set (f->sheet2, "A1", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1.00");
}

static void
test_cond_big_range (Fixture *f)
{
	set (f->sheet1, "B2", "1");
	set (f->sheet1, "IU65534", "1");
	set (f->sheet1, "B65535", "1");
	add_condition (f->sheet1, BIG, "$A$1>0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "B2", "1");
	check_text (f->sheet1, "IU65534", "1");

	set (f->sheet1, "A1", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "B2", "1.00");
	check_text (f->sheet1, "IU65534", "1.00");
	check_text (f->sheet1, "B65535", "1");
}

static void
test_cond_insert_rows (Fixture *f)
{
	GOUndo *undo = NULL;

	set (f->sheet1, "C3", "1");
	add_condition (f->sheet1, "C3", "$A$1>0");
	workbook_recalc (f->wb);

	/* Both the formatted cell and the one it reads move down. */
	g_assert_false (sheet_insert_rows (f->sheet1, 0, 2, &undo, f->cc));
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C5", "1");
	set (f->sheet1, "A3", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C5", "1.00");

	check_undo (undo);
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1.00");
	set (f->sheet1, "A1", "0");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");
}

/* The formatted cell stays put while the cell it reads moves. */
static void
test_cond_insert_between (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$A$10>0");
	g_assert_false (sheet_insert_rows (f->sheet1, 4, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A12");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A10");
}

static void
test_cond_insert_other_sheet (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");
	g_assert_false (sheet_insert_rows (f->sheet2, 0, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A3");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A1");
}

/* Relative references that move along with every formatted cell. */
static void
test_cond_insert_relative (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3:C4", "A3>0");
	g_assert_false (sheet_insert_rows (f->sheet1, 0, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C5", f->sheet1, "A5");
	check_cond_reads (f, f->sheet1, "C6", f->sheet1, "A6");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C4", f->sheet1, "A4");
}

static void
test_cond_move_input (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$A$1>0");
	move (f, f->sheet1, "A1", f->sheet1, 0, 7, &undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A8");

	check_undo_move (f, f->sheet1, "A1", f->sheet1, 0, 7, undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A1");
}

/* Move the formatted cell together with the cell it reads. */
static void
test_cond_move_both (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$C$4>0");
	move (f, f->sheet1, "C3:C4", f->sheet1, 2, 0, &undo);
	check_cond_reads (f, f->sheet1, "E3", f->sheet1, "E4");

	check_undo_move (f, f->sheet1, "C3:C4", f->sheet1, 2, 0, undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "C4");
}

/* Move the formatted cell alone, to another sheet. */
static void
test_cond_move_sheet (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$A$1>0");
	move (f, f->sheet1, "C3", f->sheet2, 2, 0, &undo);
	check_cond_reads (f, f->sheet2, "E3", f->sheet2, "A1");

	check_undo_move (f, f->sheet1, "C3", f->sheet2, 2, 0, undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A1");
}

/* The formatted cell shifts up past the deleted row. */
static void
test_cond_delete_rows (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$A$2>0");
	g_assert_false (sheet_delete_rows (f->sheet1, 0, 1, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C2", f->sheet1, "A1");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A2");
}

/* Nothing to rewrite: the formatted cell and its input move together. */
static void
test_cond_delete_relative (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "A3>0");
	g_assert_false (sheet_delete_rows (f->sheet1, 0, 1, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C2", f->sheet1, "A2");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A3");
}

/* The cell the condition reads is deleted. */
static void
check_cond_delete_input (Fixture *f, char const *cell, char const *after,
			 char const *cond, char const *input, int row)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, cell, cond);
	g_assert_false (sheet_delete_rows (f->sheet1, row, 1, &undo, f->cc));

	/*
	 * Whatever slid into the old address must not count.  Set it first
	 * so that @after is rendered afresh.
	 */
	set (f->sheet1, input, "1");
	set (f->sheet1, after, "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, after, "1");
	set (f->sheet1, input, "");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, cell, f->sheet1, input);
}

static void
test_cond_delete_input_below (Fixture *f)
{
	check_cond_delete_input (f, "C3", "C3", "$A$10>0", "A10", 9);
}

static void
test_cond_delete_input_above (Fixture *f)
{
	check_cond_delete_input (f, "C3", "C2", "$A$1>0", "A1", 0);
}

/* One condition used in two places, only one of which moves. */
static void
test_cond_insert_shared (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "$A$10>0");
	add_condition (f->sheet1, "E20", "$A$10>0");
	g_assert_false (sheet_insert_rows (f->sheet1, 4, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A12");
	check_cond_reads (f, f->sheet1, "E22", f->sheet1, "A12");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "A10");
	check_cond_reads (f, f->sheet1, "E20", f->sheet1, "A10");
}

/*
 * Rows inserted through a formatted range, where the cells above and below
 * need different relative references.
 */
static void
test_cond_insert_split (Fixture *f)
{
	GOUndo *undo = NULL;

	/* Each cell reads the one two rows up and two columns left. */
	add_condition (f->sheet1, "C3:C6", "A1>0");
	g_assert_false (sheet_insert_rows (f->sheet1, 4, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C4", f->sheet1, "A2");
	check_cond_reads (f, f->sheet1, "C7", f->sheet1, "A3");
	check_cond_reads (f, f->sheet1, "C8", f->sheet1, "A4");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C5", f->sheet1, "A3");
}

/*
 * Deleting rows clips some of these ranges, so the cells need different
 * relative references even though none of them moves.
 */
static void
test_cond_delete_clipped (Fixture *f)
{
	GOUndo *undo = NULL;

	/* C3 sums A1:A5, and so on down to C6 which sums A1:A8. */
	add_condition (f->sheet1, "C3:C6", "SUM($A$1:A5)>0");
	g_assert_false (sheet_delete_rows (f->sheet1, 6, 2, &undo, f->cc));

	check_cond_reads (f, f->sheet1, "C4", f->sheet1, "A6");
	check_cond_reads (f, f->sheet1, "C5", f->sheet1, "A6");
	check_cond_reads (f, f->sheet1, "C6", f->sheet1, "A6");
	set (f->sheet1, "A6", "1");
	set (f->sheet1, "C3", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");
	set (f->sheet1, "A6", "");
	set (f->sheet1, "A7", "1");
	set (f->sheet1, "C6", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C6", "1");
	set (f->sheet1, "A7", "");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C6", f->sheet1, "A8");
}

/* Deleting a sheet gives a new condition rather than editing the old one. */
static void
test_cond_delete_sheet (Fixture *f)
{
	WorkbookSheetState *state;
	GnmStyleConditions *before;
	GnmRange r;

	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");
	before = g_object_ref (gnm_style_get_conditions
			       (sheet_style_get (f->sheet1, 2, 2)));
	state = workbook_sheet_state_new (f->wb);
	workbook_sheet_delete (f->sheet2);
	workbook_recalc (f->wb);
	g_assert_true (gnm_style_get_conditions
		       (sheet_style_get (f->sheet1, 2, 2)) != before);
	set (f->sheet1, "C3", "1");
	workbook_recalc (f->wb);
	check_text (f->sheet1, "C3", "1");

	/* Removing the format must not upset the undo. */
	g_assert_true (range_parse (&r, "C3",
				    gnm_sheet_get_size (f->sheet1)));
	sheet_style_set_range (f->sheet1, &r, gnm_style_new_default ());

	workbook_sheet_state_restore (f->wb, state);
	g_object_unref (state);
	g_object_unref (before);
	f->sheet2 = workbook_sheet_by_name (f->wb, "Sheet2");
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A1");
}

static void
test_cond_close_workbook (Fixture *f)
{
	Workbook *wb2 = workbook_new ();
	Sheet *other = workbook_sheet_add (wb2, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	GnmStyleConditions *before;
	GnmExprTop const *texpr;
	GnmCellRef ref;
	GnmStyle *style;
	GnmStyleConditions *sc;
	GnmStyleCond *cond;
	GnmRange r;

	gnm_cellref_init (&ref, other, 0, 0, FALSE);
	texpr = gnm_expr_top_new (gnm_expr_new_cellref (&ref));
	cond = gnm_style_cond_new (GNM_STYLE_COND_CUSTOM, f->sheet1);
	gnm_style_cond_set_expr (cond, texpr, 0);
	gnm_expr_top_unref (texpr);
	style = gnm_style_new ();
	gnm_style_set_format_text (style, "0.00");
	gnm_style_cond_set_overlay (cond, style);
	gnm_style_unref (style);
	sc = gnm_style_conditions_new (f->sheet1);
	gnm_style_conditions_insert (sc, cond, -1);
	gnm_style_cond_free (cond);
	style = gnm_style_new ();
	gnm_style_set_conditions (style, sc);
	g_assert_true (range_parse (&r, "C3",
				    gnm_sheet_get_size (f->sheet1)));
	sheet_style_apply_range (f->sheet1, &r, style);

	before = gnm_style_get_conditions (sheet_style_get (f->sheet1, 2, 2));
	g_object_ref (before);
	g_object_unref (wb2);
	g_assert_true (gnm_style_get_conditions
		       (sheet_style_get (f->sheet1, 2, 2)) != before);
	g_object_unref (before);
}

/* Conditions are hash keys: different formulas should spread out. */
static void
test_cond_hash (Fixture *f)
{
	static char const *const exprs[] = { "$A$1>0", "$A$2>0", "A1>0" };
	guint32 hashes[G_N_ELEMENTS (exprs)];
	unsigned ui, uj;

	for (ui = 0; ui < G_N_ELEMENTS (exprs); ui++) {
		char *name = g_strdup_printf ("C%u", ui + 3);
		GnmCell *c;
		add_condition (f->sheet1, name, exprs[ui]);
		c = fetch (f->sheet1, name);
		hashes[ui] = gnm_style_conditions_hash
			(gnm_style_get_conditions
			 (sheet_style_get (f->sheet1,
					   c->pos.col, c->pos.row)));
		for (uj = 0; uj < ui; uj++)
			g_assert_cmpuint (hashes[ui], !=, hashes[uj]);
		g_free (name);
	}
}

/* Assert that setting @input does not turn on the condition on @name. */
static void
check_cond_ignores (Fixture *f, Sheet *sheet, char const *name,
		    Sheet *isheet, char const *input)
{
	/* The input comes first so that @name is rendered afresh. */
	set (isheet, input, "1");
	set (sheet, name, "1");
	workbook_recalc (f->wb);
	check_text (sheet, name, "1");
	set (isheet, input, "");
}

/* Rows and columns go away in the sheet that is read, but not the input. */
static void
test_cond_delete_other_sheet (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "Sheet2!$C$3>0");

	g_assert_false (sheet_delete_rows (f->sheet2, 0, 1, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "C2");
	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "C3");

	undo = NULL;
	g_assert_false (sheet_delete_cols (f->sheet2, 0, 1, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "B3");
	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "C3");
}

static void
test_cond_delete_other_sheet_input (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "Sheet2!$A$3>0");
	g_assert_false (sheet_delete_rows (f->sheet2, 2, 1, &undo, f->cc));
	check_cond_ignores (f, f->sheet1, "C3", f->sheet2, "A3");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A3");
}

/* The cell that is read moves, within its sheet and then to another. */
static void
test_cond_move_other_sheet_input (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");

	move (f, f->sheet2, "A1", f->sheet2, 0, 7, &undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A8");
	check_undo_move (f, f->sheet2, "A1", f->sheet2, 0, 7, undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A1");

	undo = NULL;
	move (f, f->sheet2, "A1", f->sheet1, 4, 8, &undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet1, "E9");
	check_undo_move (f, f->sheet2, "A1", f->sheet1, 4, 8, undo);
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A1");
}

/*
 * Each formatted cell reads its own cell in the other sheet, so an edit
 * there can affect only some of them.
 */
static void
test_cond_insert_other_sheet_relative (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3:C6", "Sheet2!A3>0");
	g_assert_false (sheet_insert_rows (f->sheet2, 4, 2, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A3");
	check_cond_reads (f, f->sheet1, "C4", f->sheet2, "A4");
	check_cond_reads (f, f->sheet1, "C5", f->sheet2, "A7");
	check_cond_reads (f, f->sheet1, "C6", f->sheet2, "A8");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C5", f->sheet2, "A5");
	check_cond_reads (f, f->sheet1, "C6", f->sheet2, "A6");
}

static void
test_cond_delete_other_sheet_relative (Fixture *f)
{
	GOUndo *undo = NULL;

	add_condition (f->sheet1, "C3:C6", "Sheet2!A3>0");
	g_assert_false (sheet_delete_rows (f->sheet2, 3, 1, &undo, f->cc));
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A3");
	check_cond_ignores (f, f->sheet1, "C4", f->sheet2, "A4");
	check_cond_reads (f, f->sheet1, "C5", f->sheet2, "A4");
	check_cond_reads (f, f->sheet1, "C6", f->sheet2, "A5");

	check_undo (undo);
	check_cond_reads (f, f->sheet1, "C4", f->sheet2, "A4");
	check_cond_reads (f, f->sheet1, "C6", f->sheet2, "A6");
}

static void
test_cond_delete_sheet_undo (Fixture *f)
{
	WorkbookSheetState *state;

	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");
	state = workbook_sheet_state_new (f->wb);
	workbook_sheet_delete (f->sheet2);
	workbook_sheet_state_restore (f->wb, state);
	g_object_unref (state);
	f->sheet2 = workbook_sheet_by_name (f->wb, "Sheet2");
	check_cond_reads (f, f->sheet1, "C3", f->sheet2, "A1");
}

/*
 * The insert rewrites the condition and the undo restores it.
 * Removing the format must not free anything the undo needs.  A mistake here
 * need not crash, so run it under valgrind.
 */
static void
test_cond_undo_after_removal (Fixture *f)
{
	GOUndo *undo = NULL;
	GnmRange r;

	add_condition (f->sheet1, "C3", "Sheet2!$A$1>0");
	g_assert_false (sheet_insert_rows (f->sheet2, 0, 2, &undo, f->cc));
	g_assert_true (range_parse (&r, "C3",
				    gnm_sheet_get_size (f->sheet1)));
	sheet_style_set_range (f->sheet1, &r, gnm_style_new_default ());
	check_undo (undo);
}

/* ---------------------------------------------------------------------- */
/* Volatility, unlinking, sheet operations and names */

static void
test_volatile_load (Fixture *f)
{
	/* A load ends by dirtying the volatile cells.  */
	set (f->sheet1, "A1", "=RAND()");
	set (f->sheet1, "B1", "=A1");
	set (f->sheet1, "C1", "=B1");
	set (f->sheet2, "A1", "=Sheet1!C1");
	set (f->sheet1, "D1", "1");
	set (f->sheet1, "E1", "=D1");
	set (f->sheet1, "F1", "=INDIRECT(\"D1\")");
	set (f->sheet1, "G1", "=F1");
	workbook_recalc (f->wb);

	workbook_queue_volatile_recalc (f->wb);
	g_assert_true (is_dirty (f->sheet1, "F1"));
	g_assert_true (is_dirty (f->sheet1, "G1"));
	g_assert_true (is_dirty (f->sheet1, "B1"));
	g_assert_true (is_dirty (f->sheet1, "C1"));
	g_assert_true (is_dirty (f->sheet2, "A1"));
	g_assert_false (is_dirty (f->sheet1, "E1"));

	/* A volatile cell that is flagged, but whose users are not. */
	workbook_recalc (f->wb);
	dependent_flag_recalc (&fetch (f->sheet1, "A1")->base);
	workbook_queue_volatile_recalc (f->wb);
	g_assert_true (is_dirty (f->sheet2, "A1"));
}

static void
test_overwrite (Fixture *f)
{
	set (f->sheet1, "B1", "=A1+SUM(A3:A4)");
	set (f->sheet1, "B1", "=A2");
	workbook_recalc (f->wb);

	/*
	 * Stricter than necessary for a tracker that over-approximates, but
	 * old static references must not be left behind.
	 */
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A3", "1");
	g_assert_false (is_dirty (f->sheet1, "B1"));

	set (f->sheet1, "B1", "7");
	set (f->sheet1, "A2", "1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 7);
}

static void
test_many_changes (Fixture *f)
{
	set (f->sheet1, "C1", "=A1+B1");
	workbook_recalc (f->wb);
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B1", "2");
	set (f->sheet1, "A1", "3");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C1", 5);
}

static void
test_delete_sheet_undo (Fixture *f)
{
	WorkbookSheetState *state;
	Sheet *sheet2 = f->sheet2;

	set (sheet2, "A1", "5");
	set (f->sheet1, "A1", "=Sheet2!A1");
	workbook_recalc (f->wb);

	state = workbook_sheet_state_new (f->wb);
	workbook_sheet_delete (sheet2);
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "A1", GNM_ERROR_REF);

	workbook_sheet_state_restore (f->wb, state);
	g_object_unref (state);
	workbook_recalc (f->wb);
	check_expr (f->sheet1, "A1", "Sheet2!A1");
	set (sheet2, "A1", "6");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "A1", 6);
}

static void
test_indirect_sheet_undo (Fixture *f)
{
	WorkbookSheetState *state;

	set (f->sheet2, "A1", "5");
	set (f->sheet1, "B1", "=INDIRECT(\"Sheet2!A1\")");
	workbook_recalc (f->wb);

	state = workbook_sheet_state_new (f->wb);
	workbook_sheet_delete (f->sheet2);
	workbook_recalc (f->wb);
	workbook_sheet_state_restore (f->wb, state);
	g_object_unref (state);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 5);
}

static void
test_indirect_new_sheet (Fixture *f)
{
	Sheet *sheet;

	set (f->sheet1, "B1", "=INDIRECT(\"Later!A1\")");
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);

	sheet = workbook_sheet_add (f->wb, -1,
				    GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	g_object_set (sheet, "name", "Later", NULL);
	set (sheet, "A1", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 5);
}

/* Also covers a name, a chain of dependents, and another workbook. */
static void
test_indirect_rename (Fixture *f)
{
	Workbook *wb2 = workbook_new ();
	Sheet *other = workbook_sheet_add (wb2, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	GnmParsePos pp;
	GnmExprTop const *texpr;

	parse_pos_init_sheet (&pp, f->sheet1);
	texpr = parse (&pp, "INDIRECT(\"Sheet2!A1\")");
	g_assert_nonnull (expr_name_add (&pp, "there", texpr, NULL, NULL));

	set (f->sheet2, "A1", "5");
	set (f->sheet1, "B1", "=INDIRECT(\"Sheet2!A1\")");
	set (f->sheet1, "C1", "=B1+1");
	set (f->sheet1, "D1", "=there+2");
	set (f->sheet1, "E1", "1");
	set (f->sheet1, "F1", "=E1");
	set (other, "A1", "=SHEETS()");
	set (other, "B1", "=INDIRECT(\"A1\")");
	workbook_recalc (f->wb);
	workbook_recalc (wb2);

	g_object_set (f->sheet2, "name", "Elsewhere", NULL);
	g_assert_true (is_dirty (f->sheet1, "B1"));
	g_assert_true (is_dirty (other, "B1"));
	g_assert_false (is_dirty (f->sheet1, "F1"));
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "C1", GNM_ERROR_REF);
	check_value_error (f->sheet1, "D1", GNM_ERROR_REF);

	g_object_set (f->sheet2, "name", "Sheet2", NULL);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C1", 6);
	check_value_float (f->sheet1, "D1", 7);
	g_object_unref (wb2);
}

static void
test_indirect_resize (Fixture *f)
{
	GOUndo *undo;
	gboolean err = FALSE;

	set (f->sheet1, "B1", "=INDIRECT(\"A70000\")");
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);

	/* The address becomes valid.  */
	undo = gnm_sheet_resize (f->sheet1, 256, 131072, f->cc, &err);
	g_assert_false (err);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 0);
	set (f->sheet1, "A70000", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 5);
	if (undo)
		g_object_unref (undo);
}

static void
test_indirect_resize_other (Fixture *f)
{
	GOUndo *undo;
	gboolean err = FALSE;

	set (f->sheet2, "B1", "=INDIRECT(\"Sheet1!A70000\")");
	workbook_recalc (f->wb);
	check_value_error (f->sheet2, "B1", GNM_ERROR_REF);

	undo = gnm_sheet_resize (f->sheet1, 256, 131072, f->cc, &err);
	g_assert_false (err);
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "B1", 0);
	set (f->sheet1, "A70000", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet2, "B1", 5);
	if (undo)
		g_object_unref (undo);
}

static void
test_dup_sheet (Fixture *f)
{
	Sheet *copy;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B1", "=A1+1");
	workbook_recalc (f->wb);

	copy = sheet_dup (f->sheet1);
	workbook_sheet_attach (f->wb, copy);
	set (copy, "A1", "10");
	workbook_recalc (f->wb);
	check_value_float (copy, "B1", 11);
	check_value_float (f->sheet1, "B1", 2);
}

static void
test_dup_sheet_explicit (Fixture *f)
{
	Sheet *copy;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B1", "=Sheet1!A1+2");

	/* A reference that names a sheet keeps reading that sheet.  */
	copy = sheet_dup (f->sheet1);
	workbook_sheet_attach (f->wb, copy);
	set (copy, "A1", "10");
	workbook_recalc (f->wb);
	check_value_float (copy, "B1", 3);
	set (f->sheet1, "A1", "5");
	workbook_recalc (f->wb);
	check_value_float (copy, "B1", 7);
}

static void
test_name_chain (Fixture *f)
{
	GnmParsePos pp;
	GnmNamedExpr *inner;

	parse_pos_init_sheet (&pp, f->sheet1);
	inner = expr_name_add (&pp, "Inner", parse (&pp, "$A$1"), NULL, NULL);
	expr_name_add (&pp, "Outer", parse (&pp, "Inner*2"), NULL, NULL);
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "B1", "=Outer");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 2);

	expr_name_set_expr (inner, parse (&pp, "$A$2"));
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 4);
}

static void
test_name_later (Fixture *f)
{
	GnmParsePos pp;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B1", "=Later*10");
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "B1", GNM_ERROR_NAME);

	parse_pos_init (&pp, f->wb, NULL, 0, 0);
	expr_name_add (&pp, "Later", parse_in (f->sheet1, "Sheet1!$A$1"),
		       NULL, NULL);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 10);

	set (f->sheet1, "A1", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 20);
}

static void
test_name_local (Fixture *f)
{
	GnmParsePos pp;

	parse_pos_init_sheet (&pp, f->sheet1);
	expr_name_add (&pp, "Here", parse (&pp, "$A$1"), NULL, NULL);
	parse_pos_init_sheet (&pp, f->sheet2);
	expr_name_add (&pp, "Here", parse (&pp, "$A$2"), NULL, NULL);

	set (f->sheet1, "B1", "=Here");
	set (f->sheet2, "B1", "=Here");
	set (f->sheet1, "A1", "1");
	set (f->sheet2, "A2", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 1);
	check_value_float (f->sheet2, "B1", 2);
}

static void
test_two_workbooks (Fixture *f)
{
	Workbook *wb2 = workbook_new ();
	Sheet *other = workbook_sheet_add (wb2, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	GnmExprTop const *texpr;
	GnmCellRef ref;

	/* Built directly, as the workbooks have no file names to parse.  */
	gnm_cellref_init (&ref, other, 0, 0, FALSE);
	texpr = gnm_expr_top_new (gnm_expr_new_cellref (&ref));
	sheet_cell_set_expr (fetch (f->sheet1, "A1"), texpr);
	gnm_expr_top_unref (texpr);
	set (f->sheet1, "B1", "=A1+1");
	set (other, "A1", "1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 2);

	set (other, "A1", "5");
	g_assert_true (is_dirty (f->sheet1, "B1"));
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 6);

	g_object_unref (wb2);
	check_expr (f->sheet1, "A1", "#REF!");

	g_assert_true (is_dirty (f->sheet1, "B1"));
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "A1", GNM_ERROR_REF);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);
}

static void
set_external (Sheet *sheet, char const *name, Sheet *target)
{
	GnmExprTop const *texpr;
	GnmCellRef ref;

	/* Always reads A1 of @target.  */
	gnm_cellref_init (&ref, target, 0, 0, FALSE);
	texpr = gnm_expr_top_new (gnm_expr_new_cellref (&ref));
	sheet_cell_set_expr (fetch (sheet, name), texpr);
	gnm_expr_top_unref (texpr);
}

/* Each workbook reads the other, so dirtiness leads back into the closing one. */
static void
test_two_workbooks_back (Fixture *f)
{
	Workbook *wb2 = workbook_new ();
	Sheet *other = workbook_sheet_add (wb2, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	GnmExprTop const *texpr;
	GnmCellRef ref;

	set (other, "A1", "1");
	set_external (f->sheet1, "A1", other);
	set (f->sheet1, "B1", "=A1+1");
	/* other!C1 reads Sheet1!B1 */
	gnm_cellref_init (&ref, f->sheet1, 1, 0, FALSE);
	texpr = gnm_expr_top_new (gnm_expr_new_cellref (&ref));
	sheet_cell_set_expr (fetch (other, "C1"), texpr);
	gnm_expr_top_unref (texpr);
	workbook_recalc (f->wb);
	workbook_recalc (wb2);
	check_value_float (other, "C1", 2);

	g_object_unref (wb2);
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);
}

static void
test_other_workbook_sheet_delete (Fixture *f)
{
	Workbook *wb2 = workbook_new ();
	Sheet *other = workbook_sheet_add (wb2, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);

	workbook_sheet_add (wb2, -1, GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	set (other, "A1", "1");
	set_external (f->sheet1, "A1", other);
	set (f->sheet1, "B1", "=A1+1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 2);

	workbook_sheet_delete (other);
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "A1", GNM_ERROR_REF);
	check_value_error (f->sheet1, "B1", GNM_ERROR_REF);
	g_object_unref (wb2);
}

static void
test_workbook_without_sheets (G_GNUC_UNUSED Fixture *f)
{
	g_object_unref (workbook_new ());
}

/* ---------------------------------------------------------------------- */
/* Dependencies that depend on values or position */

static void
test_offset_index (Fixture *f)
{
	set (f->sheet1, "A1", "1");
	set (f->sheet1, "A2", "2");
	set (f->sheet1, "A3", "4");
	set (f->sheet1, "C1", "1");
	set (f->sheet1, "B1", "=OFFSET(A1,C1,0)");
	set (f->sheet1, "B2", "=SUM(A1:INDEX(A1:A3,C1+1))");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 2);
	check_value_float (f->sheet1, "B2", 3);

	set (f->sheet1, "C1", "2");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 4);
	check_value_float (f->sheet1, "B2", 7);

	set (f->sheet1, "A3", "8");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B1", 8);
	check_value_float (f->sheet1, "B2", 11);
}

static void
test_index_reversed (Fixture *f)
{
	set (f->sheet1, "B1", "1");
	set (f->sheet1, "C1", "2");
	set (f->sheet1, "B2", "16");
	set (f->sheet1, "B7", "4");
	set (f->sheet1, "C7", "8");
	set (f->sheet1, "B20", "1000");

	/* Rows, columns, and both reversed, with mixed reference types. */
	set (f->sheet1, "D11", "=SUM(INDEX(B7:B1,1))");
	set (f->sheet1, "E11", "=SUM(INDEX(C1:B1,1,2))");
	set (f->sheet1, "F11", "=SUM(INDEX(C$7:$B1,2,1))");
	set (f->sheet1, "G11", "=SUM(INDEX($C7:B$1,0,1))");
	set (f->sheet1, "H11", "=ROWS(INDEX(C7:B1,0,1))");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "D11", 1);
	check_value_float (f->sheet1, "E11", 2);
	check_value_float (f->sheet1, "F11", 16);
	check_value_float (f->sheet1, "G11", 21);
	check_value_float (f->sheet1, "H11", 7);
}

static void
test_offset_reversed (Fixture *f)
{
	set (f->sheet1, "B1", "1");
	set (f->sheet1, "C1", "2");
	set (f->sheet1, "B2", "4");
	set (f->sheet1, "C2", "8");
	set (f->sheet1, "B3", "16");

	/* The size comes from the range, however its corners are written. */
	set (f->sheet1, "D11", "=SUM(OFFSET(B3:B1,0,0,2))");
	set (f->sheet1, "E11", "=SUM(OFFSET(C$1:$B1,0,0,1,1))");
	set (f->sheet1, "F11", "=SUM(OFFSET($C2:B$1,1,0,1))");
	set (f->sheet1, "G11", "=ROWS(OFFSET(C3:B1,0,0))");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "D11", 5);
	check_value_float (f->sheet1, "E11", 1);
	check_value_float (f->sheet1, "F11", 12);
	check_value_float (f->sheet1, "G11", 3);
}

/* Change each cell in turn and check that the formula follows. */
static void
check_follows (Fixture *f, char const *formula, char const *const *cells)
{
	/* Row 2 of column B, so that implicit intersection could apply. */
	GnmCell *cell = fetch (f->sheet1, "B2");
	unsigned ui;

	gboolean changed = FALSE;

	sheet_cell_set_text (cell, formula, NULL);
	workbook_recalc (f->wb);
	for (ui = 0; cells[ui]; ui++) {
		char *incr, *full;

		set (f->sheet1, cells[ui], "7");
		workbook_recalc (f->wb);
		incr = value_get_as_string (cell->value);
		workbook_recalc_all (f->wb);
		full = value_get_as_string (cell->value);
		if (strcmp (incr, full) != 0)
			g_test_message ("%s after %s: %s, should be %s",
					formula, cells[ui], incr, full);
		g_assert_cmpstr (incr, ==, full);
		changed |= VALUE_IS_FLOAT (cell->value) &&
			value_get_as_float (cell->value) != 0;
		g_free (incr);
		g_free (full);
		set (f->sheet1, cells[ui], "");
		workbook_recalc (f->wb);
	}
	/* Otherwise the comparisons above showed nothing. */
	if (!changed)
		g_test_message ("%s never had a value", formula);
	g_assert_true (changed);
}

static void
test_set_deps (Fixture *f)
{
	static char const *const cells[] = { "A1", "A5", "C3", "C5", "E9", NULL };
	static char const *const formulas[] = {
		"=SUM((A1,C3))",
		"=SUM((A1:A10,C1:C10))",
		"=SUM((A1,(C3,E9)))",
		"=SUM((A1,INDEX(C1:C10,5),E9))",
		"=MAX((A1:A10,C1:C10))",
		"=SUM(TheSet)",
	};
	GnmParsePos pp;
	unsigned ui;

	parse_pos_init_sheet (&pp, f->sheet1);
	expr_name_add (&pp, "TheSet", parse (&pp, "($A$1,$C$3:$C$5)"),
		       NULL, NULL);

	for (ui = 0; ui < G_N_ELEMENTS (formulas); ui++)
		check_follows (f, formulas[ui], cells);
}

/* Parentheses must not reduce a range to the formula's own row. */
static void
test_paren_args (Fixture *f)
{
	static char const *const exprs[] = {
		"=SUM((A1:A10))", "=SUM(((A1:A10)))", "=SUM((Block))",
		"=SUM(Wrapped)", "=SUM(((A1,A5)))", "=MAX((A1:A10))+3",
	};
	GnmParsePos pp;
	unsigned ui;

	parse_pos_init_sheet (&pp, f->sheet1);
	g_assert_nonnull (expr_name_add (&pp, "Block",
					 parse (&pp, "$A$1:$A$10"),
					 NULL, NULL));
	g_assert_nonnull (expr_name_add (&pp, "Wrapped",
					 parse (&pp, "($A$1:$A$10)"),
					 NULL, NULL));
	set (f->sheet1, "A1", "100");
	set (f->sheet1, "A5", "3");

	/* In row 5, which the range covers, and row 20, which it does not. */
	for (ui = 0; ui < G_N_ELEMENTS (exprs); ui++) {
		set (f->sheet1, "E5", exprs[ui]);
		set (f->sheet1, "E20", exprs[ui]);
		workbook_recalc (f->wb);
		check_value_float (f->sheet1, "E5", 103);
		check_value_float (f->sheet1, "E20", 103);
	}
}

static void
test_set_eval (Fixture *f)
{
	set (f->sheet1, "A1", "7");
	set (f->sheet1, "C1", "1");
	set (f->sheet1, "B3", "=LARGE((A1:A10,C1:C10),1)");
	workbook_recalc (f->wb);

	check_value_float (f->sheet1, "B3", 7);

	// Changes to any member are seen.
	set (f->sheet1, "C10", "20");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B3", 20);

	// In a row with data, with whole columns, nested, and in "r" and
	// second-argument positions.
	set (f->sheet1, "A2", "5");
	set (f->sheet1, "C2", "3");
	set (f->sheet1, "E2", "=LARGE((A1:A2,C1:C2),2)");
	set (f->sheet1, "F1", "=SMALL((A:A,C:C),2)");
	set (f->sheet1, "F2", "=LARGE(((A1,A2),(C1,C2)),3)");
	set (f->sheet1, "F3", "=RANK(5,(A1:A2,C1:C2))");
	set (f->sheet1, "F4", "=TRIMMEAN((A1:A2,C1:C2),0)");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "E2", 5);
	check_value_float (f->sheet1, "F1", 3);
	check_value_float (f->sheet1, "F2", 3);
	check_value_float (f->sheet1, "F3", 2);
	check_value_float (f->sheet1, "F4", 4);

	// Through a name.
	{
		GnmParsePos pp;
		parse_pos_init_sheet (&pp, f->sheet1);
		expr_name_add (&pp, "myset",
			       parse (&pp, "($A$1:$A$2,$C$1:$C$2)"),
			       NULL, NULL);
		set (f->sheet1, "F5", "=LARGE(myset,2)");
		workbook_recalc (f->wb);
		check_value_float (f->sheet1, "F5", 5);
	}

	// Functions without the flag, and members that are not ranges.
	set (f->sheet1, "G1", "=CORREL((A1,A2),C1:C2)");
	set (f->sheet1, "G2", "=ROWS((A1:A2,C1:C2))");
	{
		GnmParsePos pp;
		parse_pos_init_sheet (&pp, f->sheet1);
		set (f->sheet1, "G3", "=LARGE((A1:A2,ABS(2)),1)");
		// Extra parentheses do not hide a set.
		expr_name_add (&pp, "wrapped",
			       parse (&pp, "(($A$1:$A$2,$C$1:$C$2))"),
			       NULL, NULL);
		set (f->sheet1, "H2", "=LARGE(((A1:A2,C1:C2)),2)");
		set (f->sheet1, "H3", "=LARGE((wrapped),2)");
	}
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "G1", GNM_ERROR_VALUE);
	check_value_error (f->sheet1, "G2", GNM_ERROR_VALUE);
	check_value_error (f->sheet1, "G3", GNM_ERROR_VALUE);
	check_value_float (f->sheet1, "H2", 5);
	check_value_float (f->sheet1, "H3", 5);
}

static void
test_intersect_deps (Fixture *f)
{
	static char const *const cells[] = { "A5", NULL };

	/*
	 * The static links narrow each operand to one cell, missing A5.
	 * Evaluating the intersection adds a dynamic dependency on it.
	 */
	check_follows (f, "=A1:A10 A5:C5", cells);
}

static void
test_intersection (Fixture *f)
{
	GOUndo *undo = NULL;

	set (f->sheet1, "A2", "2");
	set (f->sheet1, "B2", "=$A$1:$A$10+1");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B2", 3);

	set (f->sheet1, "A2", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B2", 6);

	/* The formula moves, so it intersects somewhere else.  */
	g_assert_false (sheet_insert_rows (f->sheet1, 0, 1, &undo, f->cc));
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B3", 6);
	set (f->sheet1, "A3", "7");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "B3", 8);
	g_object_unref (undo);
}

static void
setup_table (Sheet *sheet)
{
	GnmParsePos pp;
	GnmRange r;

	set (sheet, "E1", "0");
	set (sheet, "B3", "=A1+A2+E1");
	set (sheet, "C3", "1");
	set (sheet, "D3", "2");
	set (sheet, "B4", "10");
	set (sheet, "B5", "20");
	parse_pos_init (&pp, sheet->workbook, sheet, 2, 3);
	gnm_cell_set_array_formula (sheet, 2, 3, 3, 4,
				    parse (&pp, "TABLE(A1,A2)"));
	range_init (&r, 2, 3, 3, 4);
	sheet_region_queue_recalc (sheet, &r);
}

static void
test_table (Fixture *f)
{
	setup_table (f->sheet1);
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C4", 11);
	check_value_float (f->sheet1, "D5", 22);

	set (f->sheet1, "C3", "3");
	set (f->sheet1, "B5", "30");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C4", 13);
	check_value_float (f->sheet1, "D5", 32);
}

static void
test_table_formula (Fixture *f)
{
	setup_table (f->sheet1);
	workbook_recalc (f->wb);

	/* The formula being tabulated reads E1. */
	if (known_bug ("TABLE does not follow its formula"))
		return;

	set (f->sheet1, "E1", "100");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "C4", 111);
}

static void
test_table_other_sheet (Fixture *f)
{
	static char const * const bad[] = {
		"TABLE(Sheet2!A1,A2)",
		"TABLE(A1,Sheet2!A2)",
		"TABLE(Sheet2!A1,)",
		"TABLE(,Sheet2!A2)",
		// Naming the table's own sheet is fine.
		"TABLE(Sheet1!A1,Sheet1!A2)"
	};
	unsigned ui;

	for (ui = 0; ui < G_N_ELEMENTS (bad); ui++) {
		GnmParsePos pp;
		GnmRange r;

		set (f->sheet1, "C3", "1");
		set (f->sheet1, "B4", "10");
		set (f->sheet1, "B3", "=A1+A2");
		parse_pos_init (&pp, f->wb, f->sheet1, 2, 3);
		gnm_cell_set_array_formula (f->sheet1, 2, 3, 2, 3,
					    parse (&pp, bad[ui]));
		range_init (&r, 2, 3, 2, 3);
		sheet_region_queue_recalc (f->sheet1, &r);
		workbook_recalc (f->wb);

		if (ui < G_N_ELEMENTS (bad) - 1)
			check_value_error (f->sheet1, "C4", GNM_ERROR_REF);
		else
			check_value_float (f->sheet1, "C4", 11);
	}
}

/* ---------------------------------------------------------------------- */
/* A dependent that is not a cell.  */

static void
check_managed (GnmDepManaged *dm, Sheet *sheet, char const *expected)
{
	GnmParsePos pp;
	char *s = gnm_expr_top_as_string (dependent_managed_get_expr (dm),
					  parse_pos_init_sheet (&pp, sheet),
					  sheet_get_conventions (sheet));
	g_assert_cmpstr (s, ==, expected);
	g_free (s);
}

static void
test_managed (Fixture *f)
{
	GnmDepManaged dm;
	GOUndo *undo = NULL;
	GnmExprTop const *texpr;

	dependent_managed_init (&dm, f->sheet1);
	texpr = parse_in (f->sheet1, "Sheet2!$A$2");
	dependent_managed_set_expr (&dm, texpr);
	gnm_expr_top_unref (texpr);

	g_assert_false (sheet_insert_rows (f->sheet2, 0, 1, &undo, f->cc));
	check_managed (&dm, f->sheet1, "Sheet2!$A$3");
	check_undo (undo);
	check_managed (&dm, f->sheet1, "Sheet2!$A$2");

	workbook_sheet_delete (f->sheet2);
	check_managed (&dm, f->sheet1, "#REF!");
	dependent_managed_set_expr (&dm, NULL);
}

/* ---------------------------------------------------------------------- */
/*
 * Random edits, checking that incremental recalculation agrees with a full
 * one.  Formulas only read rows above their own, so there are no cycles.
 */

#define NCOLS 4
#define NROWS 30

static char *
random_formula (GRand *rand, int row)
{
	int c1 = g_rand_int_range (rand, 0, NCOLS);
	int c2 = g_rand_int_range (rand, 0, NCOLS);
	int r1 = g_rand_int_range (rand, 0, row) + 1;
	int r2 = g_rand_int_range (rand, 0, row) + 1;
	char a = 'A' + c1, b = 'A' + c2;

	switch (g_rand_int_range (rand, 0, 5)) {
	case 0: return g_strdup_printf ("=%c%d+1", a, r1);
	case 1: return g_strdup_printf ("=SUM(%c%d:%c%d)", a, r1, b, r2);
	case 2: return g_strdup_printf ("=IF(%c%d>50,%c%d,Sheet2!A1)",
					a, r1, b, r2);
	case 3: return g_strdup_printf ("=SUM(%c%d:INDEX(%c%d:%c%d,1))",
					a, r1, a, r1, a, r2);
	default: return g_strdup_printf ("=MAX(%c%d,%c%d)", a, r1, b, r2);
	}
}

static char *
snapshot (Sheet *sheet)
{
	GString *res = g_string_new (NULL);
	int c, r;

	for (r = 0; r < 2 * NROWS; r++)
		for (c = 0; c < NCOLS; c++) {
			GnmCell *cell = sheet_cell_get (sheet, c, r);
			g_string_append_printf
				(res, "%c%d=%s\n", 'A' + c, r + 1,
				 cell && cell->value
				 ? value_peek_string (cell->value) : "");
		}
	return g_string_free (res, FALSE);
}

static void
test_random (Fixture *f)
{
	guint32 seed;

	for (seed = 1; seed <= 20; seed++) {
		GRand *rand = g_rand_new_with_seed (seed);
		int step;

		sheet_clear_region (f->sheet1, 0, 0, NCOLS - 1, 1000,
				    CLEAR_VALUES | CLEAR_RECALC_DEPS, f->cc);

		for (step = 0; step < 300; step++) {
			int col = g_rand_int_range (rand, 0, NCOLS);
			int row = g_rand_int_range (rand, 0, NROWS);
			int what = g_rand_int_range (rand, 0, 20);
			GnmCell *cell = sheet_cell_fetch (f->sheet1, col, row);
			GOUndo *undo = NULL;
			char *text, *incr, *full;

			if (what == 0)
				sheet_insert_rows (f->sheet1, row, 1,
						   &undo, f->cc);
			else if (what == 1)
				sheet_delete_rows (f->sheet1, row, 1,
						   &undo, f->cc);
			else if (what == 2)
				set (f->sheet2, "A1", step % 2 ? "3" : "70");
			else {
				text = what < 8 || row == 0
					? g_strdup_printf ("%d", g_rand_int_range (rand, 0, 100))
					: random_formula (rand, row);
				sheet_cell_set_text (cell, text, NULL);
				g_free (text);
			}
			if (undo) {
				if (g_rand_boolean (rand))
					go_undo_undo (undo);
				g_object_unref (undo);
			}

			/* Sometimes let several changes accumulate.  */
			if (g_rand_int_range (rand, 0, 4) == 0)
				continue;

			workbook_recalc (f->wb);
			incr = snapshot (f->sheet1);
			workbook_recalc_all (f->wb);
			full = snapshot (f->sheet1);
			if (strcmp (incr, full) != 0) {
				g_test_message ("seed %u, step %d", seed, step);
				g_assert_cmpstr (incr, ==, full);
				step = 1000;
				seed = 1000;
			}
			g_free (incr);
			g_free (full);
		}
		g_rand_free (rand);
	}
}

/* ---------------------------------------------------------------------- */
/*
 * Reference rewriting in every syntactic construct.
 *
 * Each template marks its references @like this@.  All of them lie within
 * Sheet2!A1:B2, so each edit treats all of them alike.  The formulas are
 * entered both on Sheet2 and on Sheet1.
 */

static char const *const constructs[] = {
	/* Kinds of reference */
	"@A1@", "@$A1@", "@A$1@", "@$B$2@",
	"SUM(@A1:B2@)", "SUM(@$A$1:B2@)", "SUM(@A$1:$B2@)",
	/* Unary operators and parentheses */
	"-@A1@", "+@A1@", "@A1@%", "(@A1@)", "-(@A1@+1)*2",
	/* Binary operators, with references on both sides */
	"@A1@=@B2@", "@A1@>@B2@", "@A1@<@B2@", "@A1@>=@B2@",
	"@A1@<=@B2@", "@A1@<>@B2@", "@A1@+@B2@", "@A1@-@B2@",
	"@A1@*@B2@", "@A1@/@B2@", "@A1@^@B2@", "@A1@&@B2@",
	/* Function arguments */
	"ABS(@A1@)", "SUM(@A1@,1,@B2@)", "IF(@A1@,@B2@,@A2@)",
	"ABS(SUM(ABS(@A1@)))", "SUM({1,2}*@A1@)",
	/* Constructed ranges */
	"SUM(@A1@:INDEX(@A1:B2@,2,2))", "SUM(INDEX(@A1:B2@,1,1):@B2@)",
	"SUM(OFFSET(@A1@,0,0):OFFSET(@B2@,0,0))",
	/* Sets and intersections */
	"SUM((@A1@,@B2@))", "AREAS((@A1:B2@,@A1@))",
	"SUM(@A1:B2@ @A1:A2@)",
};

typedef enum {
	EDIT_MOVE, EDIT_INSERT_ROWS, EDIT_INSERT_COLS,
	EDIT_DELETE_ROWS, EDIT_DELETE_SHEET
} Edit;

static void
edit_offset (Edit edit, int *dcol, int *drow)
{
	*dcol = (edit == EDIT_MOVE) ? 3 : (edit == EDIT_INSERT_COLS ? 2 : 0);
	*drow = (edit == EDIT_MOVE) ? 4 : (edit == EDIT_INSERT_ROWS ? 3 : 0);
}

/* Shift a reference such as "$A1:B$2", keeping the dollar signs.  */
static void
append_shifted (GString *res, char const *ref, int dcol, int drow)
{
	while (*ref) {
		if (*ref == '$' || *ref == ':')
			g_string_append_c (res, *ref++);
		else if (g_ascii_isupper (*ref))
			g_string_append_c (res, *ref++ + dcol);
		else {
			char *end;
			long row = strtol (ref, &end, 10);
			g_string_append_printf (res, "%ld", row + drow);
			ref = end;
		}
	}
}

/* Expand a template as it should read after @edit (or before, if -1).  */
static char *
expand (char const *tmpl, char const *prefix, int edit)
{
	GString *res = g_string_new (NULL);
	char **parts = g_strsplit (tmpl, "@", -1);
	int i, dcol = 0, drow = 0;

	if (edit >= 0)
		edit_offset (edit, &dcol, &drow);

	for (i = 0; parts[i]; i++) {
		if (!(i & 1))
			g_string_append (res, parts[i]);
		else if (edit == EDIT_DELETE_ROWS || edit == EDIT_DELETE_SHEET)
			g_string_append (res, "#REF!");
		else {
			g_string_append (res, prefix);
			append_shifted (res, parts[i], dcol, drow);
		}
	}
	g_strfreev (parts);
	return g_string_free (res, FALSE);
}

/* Compare an expression with a string, both in canonical form.  */
static void
check_texpr (GnmExprTop const *texpr, GnmParsePos const *pp,
	     char const *expected, char const *what)
{
	GnmConventions const *convs = sheet_get_conventions (pp->sheet);
	GnmExprTop const *texpected = gnm_expr_parse_str
		(expected, pp, GNM_EXPR_PARSE_DEFAULT, convs, NULL);
	char *s = gnm_expr_top_as_string (texpr, pp, convs);
	char *e = texpected
		? gnm_expr_top_as_string (texpected, pp, convs)
		: g_strdup (expected);

	g_assert_nonnull (texpected);
	if (strcmp (s, e)) {
		g_test_message ("%s: got %s, expected %s", what, s, e);
		g_assert_cmpstr (s, ==, e);
	}

	g_free (s);
	g_free (e);
	gnm_expr_top_unref (texpected);
}

static void
check_constructs (Sheet *host, char const *prefix, int edit,
		  int dcol, int drow)
{
	unsigned ui;

	for (ui = 0; ui < G_N_ELEMENTS (constructs); ui++) {
		GnmCell *cell = sheet_cell_get (host, 9 + dcol, 10 + ui + drow);
		char *expected;
		GnmParsePos pp;

		expected = expand (constructs[ui], prefix, edit);

		g_assert_true (cell && gnm_cell_has_expr (cell));
		check_texpr (cell->base.texpr, parse_pos_init_cell (&pp, cell),
			     expected, constructs[ui]);
		g_free (expected);
	}
}

static void
run_rewrite (Fixture *f, Edit edit)
{
	GOUndo *undo = NULL;
	WorkbookSheetState *state = NULL;
	int dcol = 0, drow = 0;
	unsigned ui;

	for (ui = 0; ui < G_N_ELEMENTS (constructs); ui++) {
		char *here = expand (constructs[ui], "", -1);
		char *there = expand (constructs[ui], "Sheet2!", -1);
		char *t1 = g_strconcat ("=", here, NULL);
		char *t2 = g_strconcat ("=", there, NULL);

		sheet_cell_set_text (sheet_cell_fetch (f->sheet2, 9, 10 + ui),
				     t1, NULL);
		sheet_cell_set_text (sheet_cell_fetch (f->sheet1, 9, 10 + ui),
				     t2, NULL);
		g_free (here);
		g_free (there);
		g_free (t1);
		g_free (t2);
	}
	check_constructs (f->sheet2, "", -1, 0, 0);
	check_constructs (f->sheet1, "Sheet2!", -1, 0, 0);

	switch (edit) {
	case EDIT_MOVE: {
		GnmExprRelocateInfo rinfo;

		parse_pos_init_sheet (&rinfo.pos, f->sheet2);
		range_init (&rinfo.origin, 0, 0, 1, 1);
		rinfo.origin_sheet = rinfo.target_sheet = f->sheet2;
		edit_offset (edit, &rinfo.col_offset, &rinfo.row_offset);
		rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
		sheet_move_range (&rinfo, &undo, f->cc);
		break;
	}
	case EDIT_INSERT_ROWS:
		drow = 3;
		g_assert_false (sheet_insert_rows (f->sheet2, 0, 3,
						   &undo, f->cc));
		break;
	case EDIT_INSERT_COLS:
		dcol = 2;
		g_assert_false (sheet_insert_cols (f->sheet2, 0, 2,
						   &undo, f->cc));
		break;
	case EDIT_DELETE_ROWS:
		drow = -2;
		g_assert_false (sheet_delete_rows (f->sheet2, 0, 2,
						   &undo, f->cc));
		break;
	case EDIT_DELETE_SHEET:
		state = workbook_sheet_state_new (f->wb);
		workbook_sheet_delete (f->sheet2);
		break;
	}

	if (edit != EDIT_DELETE_SHEET)
		check_constructs (f->sheet2, "", edit, dcol, drow);
	check_constructs (f->sheet1, "Sheet2!", edit, 0, 0);

	if (state) {
		workbook_sheet_state_restore (f->wb, state);
		g_object_unref (state);
	} else
		check_undo (undo);
	check_constructs (f->sheet2, "", -1, 0, 0);
	check_constructs (f->sheet1, "Sheet2!", -1, 0, 0);
}

static void
test_rewrite_move (Fixture *f)
{
	run_rewrite (f, EDIT_MOVE);
}

static void
test_rewrite_insert_rows (Fixture *f)
{
	run_rewrite (f, EDIT_INSERT_ROWS);
}

static void
test_rewrite_insert_cols (Fixture *f)
{
	run_rewrite (f, EDIT_INSERT_COLS);
}

static void
test_rewrite_delete_rows (Fixture *f)
{
	run_rewrite (f, EDIT_DELETE_ROWS);
}

static void
test_rewrite_delete_sheet (Fixture *f)
{
	run_rewrite (f, EDIT_DELETE_SHEET);
}

/* What a rewrite produces, a user (or a saved file) should be able to say. */
static void
test_parse_rewritten (Fixture *f)
{
	static char const *const exprs[] = {
		"sum((#REF!,#REF!))",
		"sum(#REF! #REF!)",
		"sum(#REF!:index(#REF!,2,2))",
		"sum((A1):B2)",
		"sum(Sheet2!A1:index(Sheet2!A1:B2,2,2))",
		"sum(index(Sheet2!A1:B2,1,1):Sheet2!B2)",
	};
	GnmParsePos pp;
	unsigned ui;

	parse_pos_init_sheet (&pp, f->sheet1);
	for (ui = 0; ui < G_N_ELEMENTS (exprs); ui++) {
		GnmExprTop const *texpr = gnm_expr_parse_str
			(exprs[ui], &pp, GNM_EXPR_PARSE_DEFAULT,
			 sheet_get_conventions (f->sheet1), NULL);
		if (texpr) {
			char *s = gnm_expr_top_as_string
				(texpr, &pp,
				 sheet_get_conventions (f->sheet1));
			g_assert_cmpstr (s, ==, exprs[ui]);
			g_free (s);
			gnm_expr_top_unref (texpr);
		} else
			g_test_message ("does not parse: %s", exprs[ui]);
		g_assert_nonnull (texpr);
	}
}

/* Each kind of operand of a constructed range must also evaluate. */
static void
test_range_ctor_eval (Fixture *f)
{
	static char const *const good[] = {
		"=SUM((A1):B2)",
		"=SUM(A1:(B2))",
		"=SUM(((A1)):(B2))",
		"=SUM((A1):INDEX(A1:B2,2,2))",
		"=SUM(Sheet2!A1:INDEX(Sheet2!A1:B2,2,2))",
		"=SUM(INDEX(Sheet2!A1:B2,1,1):Sheet2!B2)",
	};
	static char const *const bad_ref[] = {
		"=SUM(#REF!:B2)",
		"=SUM(A1:#REF!)",
		"=SUM(#REF!:INDEX(#REF!,2,2))",
		"=SUM((#REF!,#REF!))",
		"=SUM((A1,#REF!))",
		"=SUM(#REF! #REF!)",
		"=SUM(A1:B2 #REF!)",
		"=SUM(A1:B2:#REF!)",
	};
	static char const *const rejected[] = {
		"SUM((1+2):B2)", "SUM(1:(2))", "SUM((A1,B1):B2)",
		"SUM(#DIV/0!:B2)", "SUM(A1:nosuchname)",
		"SUM((A1,#DIV/0!))", "SUM(A1 1)",
		"SUM(A1:B2:INDEX(A1:B2,1,1))", "SUM((A1:B2):C3)",
	};
	GnmParsePos pp;
	unsigned ui;

	set (f->sheet1, "A1", "1");
	set (f->sheet1, "B2", "2");
	set (f->sheet2, "A1", "10");
	set (f->sheet2, "B2", "20");

	for (ui = 0; ui < G_N_ELEMENTS (good); ui++) {
		set (f->sheet1, "D4", good[ui]);
		workbook_recalc (f->wb);
		check_value_float (f->sheet1, "D4",
				   strstr (good[ui], "Sheet2") ? 30 : 3);
	}

	/* A leading space is still not an intersection. */
	set (f->sheet1, "D4", "= #REF!");
	workbook_recalc (f->wb);
	check_value_error (f->sheet1, "D4", GNM_ERROR_REF);

	/* Changes to the far corner must be noticed. */
	set (f->sheet1, "D4", "=SUM((A1):(B2))");
	workbook_recalc (f->wb);
	set (f->sheet1, "B2", "5");
	workbook_recalc (f->wb);
	check_value_float (f->sheet1, "D4", 6);

	for (ui = 0; ui < G_N_ELEMENTS (bad_ref); ui++) {
		set (f->sheet1, "D4", bad_ref[ui]);
		workbook_recalc (f->wb);
		check_value_error (f->sheet1, "D4", GNM_ERROR_REF);
	}

	parse_pos_init_sheet (&pp, f->sheet1);
	for (ui = 0; ui < G_N_ELEMENTS (rejected); ui++) {
		GnmExprTop const *texpr = gnm_expr_parse_str
			(rejected[ui], &pp, GNM_EXPR_PARSE_DEFAULT,
			 sheet_get_conventions (f->sheet1), NULL);
		if (texpr) {
			g_test_message ("should not parse: %s", rejected[ui]);
			gnm_expr_top_unref (texpr);
		}
		g_assert_null (texpr);
	}
	/* A rejected expression must not leave a name behind. */
	g_assert_null (expr_name_lookup (&pp, "nosuchname"));
}

/* Places other than plain cell formulas, and whole rows and columns.  */
static void
test_rewrite_containers (Fixture *f)
{
	GnmParsePos pp, pp2;
	GnmNamedExpr *global, *local;
	GOUndo *undo_rows = NULL, *undo_cols = NULL;
	GnmRange r;
	GnmCell *corner;

	parse_pos_init (&pp, f->wb, NULL, 0, 0);
	global = expr_name_add (&pp, "Global",
				parse_in (f->sheet1, "Sheet2!$A$1"),
				NULL, NULL);
	parse_pos_init_sheet (&pp2, f->sheet2);
	local = expr_name_add (&pp2, "Local", parse (&pp2, "$B$2"),
			       NULL, NULL);
	parse_pos_init (&pp, f->wb, f->sheet1, 9, 0);
	gnm_cell_set_array_formula (f->sheet1, 9, 0, 9, 1,
				    parse (&pp, "Sheet2!A1:A2*2"));
	range_init (&r, 9, 0, 9, 1);
	sheet_region_queue_recalc (f->sheet1, &r);
	set (f->sheet1, "K1", "=Global+Sheet2!Local");
	set (f->sheet1, "K2", "=SUM(Sheet2!B:B)");
	set (f->sheet1, "K3", "=SUM(Sheet2!2:2)");

	g_assert_false (sheet_insert_rows (f->sheet2, 0, 3,
					   &undo_rows, f->cc));
	g_assert_false (sheet_insert_cols (f->sheet2, 0, 2,
					   &undo_cols, f->cc));

	parse_pos_init_sheet (&pp, f->sheet1);
	check_texpr (global->texpr, &pp, "Sheet2!$C$4", "workbook name");
	parse_pos_init_sheet (&pp2, f->sheet2);
	check_texpr (local->texpr, &pp2, "$D$5", "sheet name");
	corner = fetch (f->sheet1, "J1");
	check_texpr (corner->base.texpr, parse_pos_init_cell (&pp, corner),
		     "Sheet2!C4:C5*2", "array formula");
	check_expr (f->sheet1, "K1", "Global+Sheet2!Local");
	check_expr (f->sheet1, "K2", "sum(Sheet2!D:D)");
	check_expr (f->sheet1, "K3", "sum(Sheet2!5:5)");

	check_undo (undo_cols);
	check_undo (undo_rows);
	parse_pos_init_sheet (&pp, f->sheet1);
	check_texpr (global->texpr, &pp, "Sheet2!$A$1", "workbook name");
	check_expr (f->sheet1, "K2", "sum(Sheet2!B:B)");
	check_expr (f->sheet1, "K3", "sum(Sheet2!2:2)");
}

/* ---------------------------------------------------------------------- */

static void
run_test (gconstpointer data)
{
	void (*test) (Fixture *) = data;
	Fixture f;

	f.wb = workbook_new ();
	f.sheet1 = workbook_sheet_add (f.wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f.sheet2 = workbook_sheet_add (f.wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f.cc = ctxt;

	test (&f);

	g_object_unref (f.wb);
}

static struct {
	char const *name;
	void (*test) (Fixture *);
} const tests[] = {
	{ "/dependent/chain", test_chain },
	{ "/dependent/range", test_range },
	{ "/dependent/other_sheet", test_other_sheet },
	{ "/dependent/name", test_name },
	{ "/dependent/indirect", test_indirect },
	{ "/dependent/insert_rows", test_insert_rows },
	{ "/dependent/delete_sheet", test_delete_sheet },
	{ "/dependent/clear", test_clear },
	{ "/dependent/whole_column", test_whole_column },
	{ "/dependent/delete_rows", test_delete_rows },
	{ "/dependent/move_range", test_move_range },
	{ "/dependent/3d", test_3d },
	{ "/dependent/array", test_array },
	{ "/dependent/cycle", test_cycle },
	{ "/dependent/iteration", test_iteration },
	{ "/dependent/big_range", test_big_range },
	{ "/dependent/big_range_overlap", test_big_range_overlap },
	{ "/dependent/big_range_insdel", test_big_range_insdel },
	{ "/dependent/big_range_resize", test_big_range_resize },
	{ "/dependent/cond_absolute", test_cond_absolute },
	{ "/dependent/cond_relative", test_cond_relative },
	{ "/dependent/cond_mixed", test_cond_mixed },
	{ "/dependent/cond_other_sheet", test_cond_other_sheet },
	{ "/dependent/cond_big_range", test_cond_big_range },
	{ "/dependent/cond_insert_rows", test_cond_insert_rows },
	{ "/dependent/cond_insert_between", test_cond_insert_between },
	{ "/dependent/cond_insert_other_sheet", test_cond_insert_other_sheet },
	{ "/dependent/cond_insert_relative", test_cond_insert_relative },
	{ "/dependent/cond_move_input", test_cond_move_input },
	{ "/dependent/cond_move_both", test_cond_move_both },
	{ "/dependent/cond_move_sheet", test_cond_move_sheet },
	{ "/dependent/cond_delete_rows", test_cond_delete_rows },
	{ "/dependent/cond_delete_relative", test_cond_delete_relative },
	{ "/dependent/cond_delete_input_below", test_cond_delete_input_below },
	{ "/dependent/cond_delete_input_above", test_cond_delete_input_above },
	{ "/dependent/cond_insert_shared", test_cond_insert_shared },
	{ "/dependent/cond_insert_split", test_cond_insert_split },
	{ "/dependent/cond_delete_clipped", test_cond_delete_clipped },
	{ "/dependent/cond_delete_sheet", test_cond_delete_sheet },
	{ "/dependent/cond_close_workbook", test_cond_close_workbook },
	{ "/dependent/cond_hash", test_cond_hash },
	{ "/dependent/cond_delete_other_sheet", test_cond_delete_other_sheet },
	{ "/dependent/cond_delete_other_sheet_input", test_cond_delete_other_sheet_input },
	{ "/dependent/cond_move_other_sheet_input", test_cond_move_other_sheet_input },
	{ "/dependent/cond_insert_other_sheet_relative", test_cond_insert_other_sheet_relative },
	{ "/dependent/cond_delete_other_sheet_relative", test_cond_delete_other_sheet_relative },
	{ "/dependent/cond_delete_sheet_undo", test_cond_delete_sheet_undo },
	{ "/dependent/cond_undo_after_removal", test_cond_undo_after_removal },
	{ "/dependent/volatile_load", test_volatile_load },
	{ "/dependent/overwrite", test_overwrite },
	{ "/dependent/many_changes", test_many_changes },
	{ "/dependent/delete_sheet_undo", test_delete_sheet_undo },
	{ "/dependent/indirect_sheet_undo", test_indirect_sheet_undo },
	{ "/dependent/indirect_new_sheet", test_indirect_new_sheet },
	{ "/dependent/indirect_rename", test_indirect_rename },
	{ "/dependent/indirect_resize", test_indirect_resize },
	{ "/dependent/indirect_resize_other", test_indirect_resize_other },
	{ "/dependent/dup_sheet", test_dup_sheet },
	{ "/dependent/dup_sheet_explicit", test_dup_sheet_explicit },
	{ "/dependent/name_chain", test_name_chain },
	{ "/dependent/name_later", test_name_later },
	{ "/dependent/name_local", test_name_local },
	{ "/dependent/two_workbooks", test_two_workbooks },
	{ "/dependent/workbook_without_sheets", test_workbook_without_sheets },
	{ "/dependent/two_workbooks_back", test_two_workbooks_back },
	{ "/dependent/other_workbook_sheet_delete", test_other_workbook_sheet_delete },
	{ "/dependent/offset_index", test_offset_index },
	{ "/dependent/index_reversed", test_index_reversed },
	{ "/dependent/offset_reversed", test_offset_reversed },
	{ "/dependent/set_deps", test_set_deps },
	{ "/dependent/paren_args", test_paren_args },
	{ "/dependent/set_eval", test_set_eval },
	{ "/dependent/intersect_deps", test_intersect_deps },
	{ "/dependent/intersection", test_intersection },
	{ "/dependent/table", test_table },
	{ "/dependent/table_formula", test_table_formula },
	{ "/dependent/table_other_sheet", test_table_other_sheet },
	{ "/dependent/managed", test_managed },
	{ "/dependent/random", test_random },
	{ "/dependent/rewrite_move", test_rewrite_move },
	{ "/dependent/rewrite_insert_rows", test_rewrite_insert_rows },
	{ "/dependent/rewrite_insert_cols", test_rewrite_insert_cols },
	{ "/dependent/rewrite_delete_rows", test_rewrite_delete_rows },
	{ "/dependent/rewrite_delete_sheet", test_rewrite_delete_sheet },
	{ "/dependent/rewrite_containers", test_rewrite_containers },
	{ "/dependent/parse_rewritten", test_parse_rewritten },
	{ "/dependent/range_ctor_eval", test_range_ctor_eval },
};

int
main (int argc, char **argv)
{
	GOErrorInfo *errs = NULL;
	unsigned ui;
	int res;

	g_setenv ("LC_ALL", "C", TRUE);
	argv = (char **) gnm_pre_parse_init (argc, (char const **) argv);
	gnm_conf_set_persistence (FALSE);
	gnm_init ();

	g_test_init (&argc, &argv, NULL);
	g_test_set_nonfatal_assertions ();

	ctxt = GO_CMD_CONTEXT (gnm_cmd_context_stderr_new ());
	gnm_plugins_init (ctxt);
	go_plugin_db_activate_plugin_list (go_plugins_get_available_plugins (), &errs);
	if (errs != NULL)
		go_error_info_free (errs);

	for (ui = 0; ui < G_N_ELEMENTS (tests); ui++)
		g_test_add_data_func (tests[ui].name,
				      (gconstpointer)tests[ui].test,
				      run_test);

	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
