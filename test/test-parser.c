/*
 * test-parser.c: Tests for the Gnumeric expression parser.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /parser/.
 *
 * The point of these tests is to probe properties of the parser (precedence,
 * associativity, reference decoding, error reporting, round-tripping) rather
 * than to freeze the current pretty-printed output of any one expression.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <parse-util.h>
#include <expr.h>
#include <expr-impl.h>
#include <position.h>
#include <workbook.h>
#include <sheet.h>
#include <value.h>
#include <func.h>
#include <expr-name.h>
#include <gnm-format.h>
#include <print-info.h>
#include <xml-sax.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	GnmParsePos pp;
} ParserFixture;

static ParserFixture *
fixture_new (void)
{
	ParserFixture *f = g_new0 (ParserFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	parse_pos_init (&f->pp, f->wb, f->sheet, 0, 0);

	return f;
}

static void
fixture_free (ParserFixture *f)
{
	g_object_unref (f->wb);
	g_free (f);
}

static GnmExprTop const *
parse_with_flags (ParserFixture *f, char const *text,
		  GnmExprParseFlags flags, GnmParseError *perr)
{
	parse_error_init (perr);
	return gnm_expr_parse_str (text, &f->pp, flags,
				   gnm_conventions_default, perr);
}

static GnmExprTop const *
parse_ok (ParserFixture *f, char const *text)
{
	GnmParseError perr;
	GnmExprTop const *texpr = parse_with_flags (f, text, GNM_EXPR_PARSE_DEFAULT,
						    &perr);

	if (texpr == NULL) {
		g_test_message ("Failed to parse \"%s\": %s", text,
				(perr.err != NULL && perr.err->message != NULL)
				? perr.err->message : "(no error message)");
		g_assert_nonnull (texpr);
	}

	parse_error_free (&perr);
	return texpr;
}

static GnmExprTop const *
parse_ok_using (ParserFixture *f, char const *text, GnmConventions const *convs)
{
	GnmParseError perr;
	GnmExprTop const *texpr;

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str (text, &f->pp, GNM_EXPR_PARSE_DEFAULT,
				    convs, &perr);

	if (texpr == NULL) {
		g_test_message ("Failed to parse \"%s\": %s", text,
				(perr.err != NULL && perr.err->message != NULL)
				? perr.err->message : "(no error message)");
		g_assert_nonnull (texpr);
	}

	parse_error_free (&perr);
	return texpr;
}

static void
parse_fails (ParserFixture *f, char const *text, ParseErrorID expected)
{
	GnmParseError perr;
	GnmExprTop const *texpr = parse_with_flags (f, text, GNM_EXPR_PARSE_DEFAULT,
						    &perr);

	if (texpr != NULL) {
		char *as_string = gnm_expr_top_as_string (texpr, &f->pp,
							  gnm_conventions_default);
		g_test_message ("Expected \"%s\" to fail, but it parsed as \"%s\".",
				text, as_string);
		g_free (as_string);
		gnm_expr_top_unref (texpr);
	}
	g_assert_null (texpr);

	g_assert_nonnull (perr.err);
	if (perr.err->code != (int) expected) {
		g_test_message ("Parsing \"%s\" failed with code %d (%s), "
				"expected code %d.",
				text, perr.err->code, perr.err->message,
				(int) expected);
	}
	g_assert_cmpint (perr.err->code, ==, (int) expected);

	parse_error_free (&perr);
}

static void
parse_must_fail_with_flags (ParserFixture *f, char const *text,
			    GnmExprParseFlags flags)
{
	GnmParseError perr;
	GnmExprTop const *texpr = parse_with_flags (f, text, flags, &perr);

	if (texpr != NULL) {
		char *as_string = gnm_expr_top_as_string (texpr, &f->pp,
							  gnm_conventions_default);
		g_test_message ("Expected \"%s\" to be rejected, but it parsed "
				"as \"%s\".", text, as_string);
		g_free (as_string);
		gnm_expr_top_unref (texpr);
	}
	g_assert_null (texpr);
	g_assert_nonnull (perr.err);

	parse_error_free (&perr);
}

static void
parse_must_fail (ParserFixture *f, char const *text)
{
	parse_must_fail_with_flags (f, text, GNM_EXPR_PARSE_DEFAULT);
}

static void
parse_must_fail_using (ParserFixture *f, char const *text,
		       GnmConventions const *convs)
{
	GnmParseError perr;
	GnmExprTop const *texpr;

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str (text, &f->pp, GNM_EXPR_PARSE_DEFAULT,
				    convs, &perr);

	if (texpr != NULL) {
		char *as_string = gnm_expr_top_as_string (texpr, &f->pp, convs);
		g_test_message ("Expected \"%s\" to be rejected, but it parsed "
				"as \"%s\".", text, as_string);
		g_free (as_string);
		gnm_expr_top_unref (texpr);
	}
	g_assert_null (texpr);

	parse_error_free (&perr);
}

static GnmValue *
eval (ParserFixture *f, GnmExprTop const *texpr)
{
	GnmEvalPos ep;

	eval_pos_init_sheet (&ep, f->sheet);
	return gnm_expr_top_eval (texpr, &ep, GNM_EXPR_EVAL_PERMIT_NON_SCALAR);
}

static GnmExprOp
root_oper (GnmExprTop const *texpr)
{
	g_assert_nonnull (texpr);
	return gnm_expr_get_oper (texpr->expr);
}

static void
assert_eval_number (ParserFixture *f, char const *text, gnm_float expected)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue *value = eval (f, texpr);

	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat_with_epsilon (value_get_as_float (value), expected,
					1e-9);

	value_release (value);
	gnm_expr_top_unref (texpr);
}

static void
assert_eval_bool (ParserFixture *f, char const *text, gboolean expected)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue *value = eval (f, texpr);

	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_BOOLEAN);
	g_assert_cmpint (value->v_bool.val, ==, expected);

	value_release (value);
	gnm_expr_top_unref (texpr);
}

static void
assert_eval_string (ParserFixture *f, char const *text, char const *expected)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue *value = eval (f, texpr);

	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (value), ==, expected);

	value_release (value);
	gnm_expr_top_unref (texpr);
}

// -------------------------------------------------------------------------
// Constants
// -------------------------------------------------------------------------

static void
test_constants (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmValue const *value;

	texpr = parse_ok (f, "42");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat_with_epsilon (value_get_as_float (value), 42, 1e-12);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "1e3");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpfloat_with_epsilon (value_get_as_float (value), 1000, 1e-12);
	gnm_expr_top_unref (texpr);

	// Exponents must work with an uppercase E and no explicit sign.
	texpr = parse_ok (f, "1.02E14");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat_with_epsilon (value_get_as_float (value), 1.02e14,
					1e-9 * 1.02e14);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "TRUE");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_BOOLEAN);
	g_assert (value->v_bool.val);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "FALSE");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_BOOLEAN);
	g_assert (!value->v_bool.val);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "\"hello\"");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (value), ==, "hello");
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "\"\"");
	value = gnm_expr_top_get_constant (texpr);
	g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (value), ==, "");
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Evaluation results: these catch precedence/associativity mistakes
// without depending on how the parser prints the expression back.
// -------------------------------------------------------------------------

static void
test_evaluation (void)
{
	ParserFixture *f = fixture_new ();

	assert_eval_number (f, "1+2*3", 7);
	assert_eval_number (f, "(1+2)*3", 9);
	assert_eval_number (f, "10-2-3", 5);
	assert_eval_number (f, "8/2/2", 2);
	assert_eval_number (f, "2^3^2", 512);
	assert_eval_number (f, "(2^3)^2", 64);
	assert_eval_number (f, "100%", 1);
	assert_eval_number (f, "1++2", 3);
	assert_eval_number (f, "--5", 5);
	assert_eval_number (f, "SUM(1,2,3)", 6);
	assert_eval_number (f, "IF(1<2,10,20)", 10);
	assert_eval_number (f, "IF(1>2,10,20)", 20);

	assert_eval_bool (f, "1<2", TRUE);
	assert_eval_bool (f, "2<=2", TRUE);
	assert_eval_bool (f, "3>4", FALSE);
	assert_eval_bool (f, "1<>2", TRUE);
	assert_eval_bool (f, "1=1", TRUE);

	assert_eval_string (f, "\"foo\"&\"bar\"", "foobar");

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Cell and range references
// -------------------------------------------------------------------------

static char *
cell_label (int col, int row)
{
	return g_strdup_printf ("%s%d", col_name (col), row + 1);
}

static void
assert_range_full (ParserFixture *f, char const *text,
		   GnmExprParseFlags flags, GnmConventions const *convs,
		   int a_col, int a_row, int b_col, int b_row,
		   gboolean col_relative, gboolean row_relative)
{
	GnmParseError perr;
	GnmExprTop const *texpr;
	GnmValue *range;
	GnmRangeRef const *rr;

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str (text, &f->pp, flags, convs, &perr);
	if (texpr == NULL)
		g_test_message ("Failed to parse \"%s\".", text);
	g_assert_nonnull (texpr);

	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	g_assert_cmpint (range->v_any.type, ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, a_col);
	g_assert_cmpint (rr->a.row, ==, a_row);
	g_assert_cmpint (rr->b.col, ==, b_col);
	g_assert_cmpint (rr->b.row, ==, b_row);
	// A whole-column range has relative columns and fixed rows; a
	// whole-row range is the other way around.
	g_assert_cmpint (rr->a.col_relative, ==, col_relative);
	g_assert_cmpint (rr->a.row_relative, ==, row_relative);
	g_assert_cmpint (rr->b.col_relative, ==, col_relative);
	g_assert_cmpint (rr->b.row_relative, ==, row_relative);

	value_release (range);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);
}

static void
assert_range_with_flags (ParserFixture *f, char const *text,
			 GnmExprParseFlags flags,
			 int a_col, int a_row, int b_col, int b_row,
			 gboolean col_relative, gboolean row_relative)
{
	assert_range_full (f, text, flags, gnm_conventions_default,
			   a_col, a_row, b_col, b_row,
			   col_relative, row_relative);
}

static void
assert_range_using (ParserFixture *f, char const *text,
		    GnmConventions const *convs,
		    int a_col, int a_row, int b_col, int b_row,
		    gboolean col_relative, gboolean row_relative)
{
	assert_range_full (f, text, GNM_EXPR_PARSE_DEFAULT, convs,
			   a_col, a_row, b_col, b_row,
			   col_relative, row_relative);
}

static void
assert_range (ParserFixture *f, char const *text,
	      int a_col, int a_row, int b_col, int b_row,
	      gboolean col_relative, gboolean row_relative)
{
	assert_range_full (f, text, GNM_EXPR_PARSE_DEFAULT,
			   gnm_conventions_default,
			   a_col, a_row, b_col, b_row,
			   col_relative, row_relative);
}

static void
assert_cellref_full (ParserFixture *f, char const *text,
		     GnmExprParseFlags flags, GnmConventions const *convs,
		     int col, int row,
		     gboolean col_relative, gboolean row_relative)
{
	GnmParseError perr;
	GnmExprTop const *texpr;
	GnmCellRef const *ref;

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str (text, &f->pp, flags, convs, &perr);
	if (texpr == NULL)
		g_test_message ("Failed to parse \"%s\".", text);
	g_assert_nonnull (texpr);

	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, col);
	g_assert_cmpint (ref->row, ==, row);
	g_assert_cmpint (ref->col_relative, ==, col_relative);
	g_assert_cmpint (ref->row_relative, ==, row_relative);

	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);
}

static void
assert_cellref_with_flags (ParserFixture *f, char const *text,
			   GnmExprParseFlags flags,
			   int col, int row,
			   gboolean col_relative, gboolean row_relative)
{
	assert_cellref_full (f, text, flags, gnm_conventions_default,
			     col, row, col_relative, row_relative);
}

static void
assert_cellref_using (ParserFixture *f, char const *text,
		      GnmConventions const *convs,
		      int col, int row,
		      gboolean col_relative, gboolean row_relative)
{
	assert_cellref_full (f, text, GNM_EXPR_PARSE_DEFAULT, convs,
			     col, row, col_relative, row_relative);
}

// Check that @text parses and prints back as @expected with @convs.
static void
assert_prints_using (ParserFixture *f, char const *text, char const *expected,
		     GnmConventions const *convs)
{
	GnmExprTop const *texpr = parse_ok_using (f, text, convs);
	char *printed = gnm_expr_top_as_string (texpr, &f->pp, convs);

	if (strcmp (printed, expected) != 0)
		g_test_message ("\"%s\" printed as \"%s\", expected \"%s\".",
				text, printed, expected);
	g_assert_cmpstr (printed, ==, expected);
	g_free (printed);
	gnm_expr_top_unref (texpr);
}

// Check that @text prints back exactly as written with the default
// conventions; this pins the output side of relative references at the
// fixture's parse position.
static void
assert_prints (ParserFixture *f, char const *text)
{
	assert_prints_using (f, text, text, gnm_conventions_default);
}

// Check that parsing and printing @text with @convs is stable: the
// printed form parses back to an equal expression and prints again as
// itself.
static void
assert_roundtrip_using (ParserFixture *f, char const *text,
			GnmConventions const *convs)
{
	GnmExprTop const *first = parse_ok_using (f, text, convs);
	char *printed = gnm_expr_top_as_string (first, &f->pp, convs);
	GnmExprTop const *second = parse_ok_using (f, printed, convs);
	char *printed2;

	if (!gnm_expr_top_equal (first, second))
		g_test_message ("Round-trip changed \"%s\": printed \"%s\".",
				text, printed);
	g_assert (gnm_expr_top_equal (first, second));

	printed2 = gnm_expr_top_as_string (second, &f->pp, convs);
	g_assert_cmpstr (printed2, ==, printed);

	g_free (printed2);
	gnm_expr_top_unref (second);
	g_free (printed);
	gnm_expr_top_unref (first);
}

static void
test_cellrefs (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmCellRef const *ref;
	GnmValue *range;
	GnmRangeRef const *rr;
	int last_col = gnm_sheet_get_last_col (f->sheet);
	int last_row = gnm_sheet_get_last_row (f->sheet);
	char *label;
	char *first_col;
	char *last_col_name;
	char *range_text;

	texpr = parse_ok (f, "A1");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 0);
	g_assert_cmpint (ref->row, ==, 0);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "$B$2");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 1);
	g_assert_cmpint (ref->row, ==, 1);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "$A1");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert (!ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "A$1");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert (ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "Sheet1!C3");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert (ref->sheet == f->sheet);
	g_assert_cmpint (ref->col, ==, 2);
	g_assert_cmpint (ref->row, ==, 2);
	gnm_expr_top_unref (texpr);

	// A range reference must be reported as a cellrange value.
	texpr = parse_ok (f, "A1:B2");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	g_assert_cmpint (range->v_any.type, ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert_cmpint (rr->b.row, ==, 1);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// The last cell of the sheet is valid.
	label = cell_label (last_col, last_row);
	texpr = parse_ok (f, label);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, last_col);
	g_assert_cmpint (ref->row, ==, last_row);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);
	g_free (label);

	// ... and so is the fully absolute spelling.
	label = g_strdup_printf ("$%s$%d", col_name (last_col), last_row + 1);
	texpr = parse_ok (f, label);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, last_col);
	g_assert_cmpint (ref->row, ==, last_row);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);
	g_free (label);

	// One column or row beyond the sheet must be rejected.
	label = cell_label (last_col + 1, 0);
	parse_fails (f, label, PERR_UNKNOWN_NAME);
	g_free (label);

	label = cell_label (last_col, last_row + 1);
	parse_fails (f, label, PERR_UNKNOWN_NAME);
	g_free (label);

	parse_fails (f, "A0", PERR_UNKNOWN_NAME);

	// A range covering the entire sheet is valid.
	first_col = g_strdup (col_name (0));
	last_col_name = g_strdup (col_name (last_col));
	range_text = g_strdup_printf ("%s1:%s%d", first_col, last_col_name,
				      last_row + 1);
	texpr = parse_ok (f, range_text);
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, last_col);
	g_assert_cmpint (rr->b.row, ==, last_row);
	value_release (range);
	gnm_expr_top_unref (texpr);
	g_free (range_text);

	// A range reaching beyond the sheet is not valid.
	range_text = g_strdup_printf ("%s1:%s1", first_col,
				      col_name (last_col + 1));
	parse_fails (f, range_text, PERR_INVALID_EXPRESSION);
	g_free (range_text);

	g_free (last_col_name);
	g_free (first_col);

	// Relative references are stored as offsets from the parse position,
	// so the same text means different cells when entered elsewhere.
	f->pp.eval.col = 5;
	f->pp.eval.row = 7;

	texpr = parse_ok (f, "C42");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 2 - 5);
	g_assert_cmpint (ref->row, ==, 41 - 7);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	// Absolute references do not move with the position.
	texpr = parse_ok (f, "$C$42");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 2);
	g_assert_cmpint (ref->row, ==, 41);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	// Each half of a mixed reference follows its own mode.
	texpr = parse_ok (f, "$C42");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 2);
	g_assert_cmpint (ref->row, ==, 41 - 7);
	g_assert (!ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "C$42");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 2 - 5);
	g_assert_cmpint (ref->row, ==, 41);
	g_assert (ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	// Range endpoints move with the position the same way; whole-column
	// and whole-row ranges shift only their relative dimension.
	assert_range (f, "A1:B2", 0 - 5, 0 - 7, 1 - 5, 1 - 7, TRUE, TRUE);
	assert_range (f, "K:Z", 10 - 5, 0, 25 - 5, last_row, TRUE, FALSE);
	assert_range (f, "3:5", 0, 2 - 7, last_col, 4 - 7, FALSE, TRUE);

	// Printing at that position must put the offsets back.
	assert_prints (f, "C42");
	assert_prints (f, "$C$42");
	assert_prints (f, "$C42");
	assert_prints (f, "C$42");
	assert_prints (f, "Sheet1!C42");
	assert_prints (f, "A1:B2");
	assert_prints (f, "K:Z");
	assert_prints (f, "$K:$Z");
	assert_prints (f, "3:5");
	assert_prints (f, "$3:$5");

	// cellref_parse, the XML reader's helper, accepts A1 and falls back
	// to R1C1.
	{
		GnmSheetSize const *ss = gnm_sheet_get_size (f->sheet);
		GnmCellPos zero = { 0, 0 };
		GnmCellRef parsed;
		char const *end;

		end = cellref_parse (&parsed, ss, "B2", &zero);
		g_assert_nonnull (end);
		g_assert_cmpint (*end, ==, '\0');
		g_assert_cmpint (parsed.col, ==, 1);
		g_assert_cmpint (parsed.row, ==, 1);
		g_assert (parsed.col_relative && parsed.row_relative);

		end = cellref_parse (&parsed, ss, "R[2]C[-3]", &zero);
		g_assert_nonnull (end);
		g_assert_cmpint (*end, ==, '\0');
		g_assert_cmpint (parsed.col, ==, -3);
		g_assert_cmpint (parsed.row, ==, 2);
		g_assert (parsed.col_relative && parsed.row_relative);

		end = cellref_parse (&parsed, ss, "RC", &zero);
		g_assert_nonnull (end);
		g_assert_cmpint (*end, ==, '\0');
		g_assert_cmpint (parsed.col, ==, 0);
		g_assert_cmpint (parsed.row, ==, 0);
		g_assert (parsed.col_relative && parsed.row_relative);
	}

	// A broken reference parses to the invalid_sheet sentinel with a
	// fully initialised singleton.
	{
		GnmRangeRef rr;
		char const *end;

		memset (&rr, 0x5a, sizeof (rr));
		end = rangeref_parse (&rr, "Sheet1!#REF!", &f->pp,
				      gnm_conventions_default);
		g_assert_nonnull (end);
		g_assert_cmpint (*end, ==, '\0');
		g_assert (rr.a.sheet == invalid_sheet);
		g_assert (rr.b.sheet == invalid_sheet);
		g_assert_cmpint (rr.a.col, ==, 0);
		g_assert_cmpint (rr.b.col, ==, 0);
		g_assert_cmpint (rr.a.row, ==, 0);
		g_assert_cmpint (rr.b.row, ==, 0);
		g_assert (!rr.a.col_relative && !rr.b.col_relative);
		g_assert (!rr.a.row_relative && !rr.b.row_relative);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Column names must not decode through integer overflow.
// -------------------------------------------------------------------------

static void
test_column_overflow (void)
{
	ParserFixture *f = fixture_new ();
	GnmSheetSize big = { G_MAXINT, G_MAXINT };
	int col;
	unsigned char relative;
	char const *after;

	// Bijective base-26: A is column 1 and IV is column 256.
	// "MWLQKWW" is column 2^32+1, which wraps to column 1 -- "A" --
	// in 32-bit arithmetic; "ZZZZZZZ" wraps to a negative column.
	// Such names must be parsed as names, never as wrapped references.
	{
		static char const *const names[] = {
			"ABCDEFG1", "MWLQKWW1", "ZZZZZZZ1"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (names); i++) {
			GnmExprTop const *texpr = parse_ok (f, names[i]);

			g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
			g_assert_null (gnm_expr_top_get_cellref (texpr));

			gnm_expr_top_unref (texpr);
		}
	}

	// Directly: even with a sheet size that permits very large
	// columns, names that do not fit an int must be rejected.
	after = col_parse ("MWLQKWW", &big, &col, &relative);
	g_assert_null (after);

	after = col_parse ("ZZZZZZZ", &big, &col, &relative);
	g_assert_null (after);

	// ... while a large name that does fit still parses.
	after = col_parse ("ABCDEFG", &big, &col, &relative);
	g_assert_nonnull (after);
	g_assert_cmpint (*after, ==, '\0');
	g_assert_cmpint (col, ==, 334123302);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Whole-column and whole-row range references.
// -------------------------------------------------------------------------

static void
test_range_refs (void)
{
	ParserFixture *f = fixture_new ();
	int last_col = gnm_sheet_get_last_col (f->sheet);
	int last_row = gnm_sheet_get_last_row (f->sheet);
	char *first_name = g_strdup (col_name (0));
	char *last_name = g_strdup (col_name (last_col));
	char *beyond_name = g_strdup (col_name (last_col + 1));
	char *text;
	GnmExprTop const *texpr;
	GnmValue *range;
	GnmRangeRef const *rr;

	// Whole-column ranges: relative columns, fixed rows.
	assert_range (f, "K:Z", 10, 0, 25, last_row, TRUE, FALSE);
	assert_range (f, "K:K", 10, 0, 10, last_row, TRUE, FALSE);
	assert_range (f, "Z:Z", 25, 0, 25, last_row, TRUE, FALSE);

	text = g_strdup_printf ("%s:%s", first_name, last_name);
	assert_range (f, text, 0, 0, last_col, last_row, TRUE, FALSE);
	g_free (text);
	text = g_strdup_printf ("%s:%s", last_name, last_name);
	assert_range (f, text, last_col, 0, last_col, last_row, TRUE, FALSE);
	g_free (text);

	// Absolute column references stay absolute.
	texpr = parse_ok (f, "$K:$Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 10);
	g_assert_cmpint (rr->b.col, ==, 25);
	g_assert (!rr->a.col_relative);
	g_assert (!rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// Mixed absolute/relative columns keep each endpoint's own flag.
	texpr = parse_ok (f, "$K:Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (!rr->a.col_relative);
	g_assert (rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "K:$Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (rr->a.col_relative);
	g_assert (!rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// A sheet-qualified whole-column range.
	texpr = parse_ok (f, "Sheet1!K:Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (rr->a.sheet == f->sheet);
	g_assert_cmpint (rr->a.col, ==, 10);
	g_assert_cmpint (rr->b.col, ==, 25);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// Whole-row ranges: fixed columns, relative rows.
	text = g_strdup_printf ("1:%d", last_row + 1);
	assert_range (f, text, 0, 0, last_col, last_row, FALSE, TRUE);
	g_free (text);
	assert_range (f, "3:5", 0, 2, last_col, 4, FALSE, TRUE);

	// Ranges reaching beyond the sheet must be rejected.
	text = g_strdup_printf ("%s:%s", first_name, beyond_name);
	parse_fails (f, text, PERR_INVALID_EXPRESSION);
	g_free (text);

	text = g_strdup_printf ("%s:%s", beyond_name, beyond_name);
	parse_fails (f, text, PERR_INVALID_EXPRESSION);
	g_free (text);

	text = g_strdup_printf ("%s:%s", beyond_name, last_name);
	parse_fails (f, text, PERR_INVALID_EXPRESSION);
	g_free (text);

	text = g_strdup_printf ("1:%d", last_row + 2);
	parse_fails (f, text, PERR_INVALID_EXPRESSION);
	g_free (text);

	text = g_strdup_printf ("%d:1", last_row + 2);
	parse_fails (f, text, PERR_INVALID_EXPRESSION);
	g_free (text);

	parse_fails (f, "0:5", PERR_INVALID_EXPRESSION);
	parse_fails (f, "A:0", PERR_INVALID_EXPRESSION);

	g_free (beyond_name);
	g_free (last_name);
	g_free (first_name);
	fixture_free (f);
}

// -------------------------------------------------------------------------
// Error reporting
// -------------------------------------------------------------------------

static void
test_errors (void)
{
	ParserFixture *f = fixture_new ();

	parse_fails (f, "", PERR_INVALID_EXPRESSION);
	parse_fails (f, "(", PERR_MISSING_PAREN_CLOSE);
	parse_fails (f, ")", PERR_MISSING_PAREN_OPEN);
	parse_fails (f, "\"abc", PERR_MISSING_CLOSING_QUOTE);
	parse_fails (f, "1,2", PERR_MULTIPLE_EXPRESSIONS);
	parse_fails (f, "1e999", PERR_OUT_OF_RANGE);
	parse_fails (f, "1.2.3", PERR_INVALID_EXPRESSION);
	parse_fails (f, "(1,2)", PERR_SET_CONTENT_MUST_BE_RANGE);
	parse_fails (f, "1 2", PERR_SET_CONTENT_MUST_BE_RANGE);
	parse_fails (f, "A1:B2:INDEX(A1:A5,2)", PERR_UNEXPECTED_TOKEN);
	parse_fails (f, "#foo", PERR_UNEXPECTED_TOKEN);

	// Errors carry a span inside the input text.
	{
		static char const *const bad[] = { "1+", "SUM(", "\"abc" };
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (bad); i++) {
			GnmParseError perr;
			GnmExprTop const *texpr;

			parse_error_init (&perr);
			texpr = gnm_expr_parse_str (bad[i], &f->pp,
						    GNM_EXPR_PARSE_DEFAULT,
						    gnm_conventions_default,
						    &perr);
			g_assert_null (texpr);
			g_assert_nonnull (perr.err);
			g_assert_cmpint (perr.begin_char, >=, 0);
			g_assert_cmpint (perr.end_char, >=, perr.begin_char);
			g_assert_cmpint (perr.end_char, <=, (gint) strlen (bad[i]));
			parse_error_free (&perr);
		}
	}

	// Calling without an error object is fine.
	{
		GnmExprTop const *texpr = gnm_expr_parse_str ("1+", &f->pp,
							      GNM_EXPR_PARSE_DEFAULT,
							      gnm_conventions_default,
							      NULL);
		g_assert_null (texpr);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// C-isms that must not be accepted as spreadsheet syntax.
// -------------------------------------------------------------------------

static void
test_c_isms (void)
{
	// C floating-point spellings, with and without unary signs.  These
	// are identifiers, so they are only rejected when unknown names are
	// not allowed to become placeholders.
	static char const *const bad_names[] = {
		"NaN", "nan", "NAN",
		"Inf", "inf", "INF",
		"Infinity", "infinity", "INFINITY",
		"+NaN", "-NaN", "+Inf", "-Inf",
		"+Infinity", "-Infinity"
	};
	// C numeric literal spellings.  These must be rejected regardless of
	// how unknown names are treated.
	static char const *const bad_literals[] = {
		// C numeric prefixes.
		"0x123", "0X1F", "0xff", "0x1p3",
		"0b101", "0B101",
		"0o755", "0O755",

		// C integer and floating-point suffixes.
		"1u", "1U", "1l", "1L",
		"1ul", "1UL", "1ull", "1ULL",
		"1.0f", "1.0F", "1.0l", "1.0L",

		// C digit separators and incomplete exponents.
		"1_000",
		"1e", "1e+", "1.0e",

		// Windows/other-language "d" exponents instead of "e".
		"1.0d+20", "1.0D+20", "1.0d-5", "1.0d20", "1d20", "1.0d",

		// MSVC printf-style spellings.
		"#INF", "1.#INF", "-1.#IND"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (bad_names); i++)
		parse_must_fail_with_flags (f, bad_names[i],
					    GNM_EXPR_PARSE_UNKNOWN_NAMES_ARE_INVALID);
	for (i = 0; i < G_N_ELEMENTS (bad_literals); i++)
		parse_must_fail (f, bad_literals[i]);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Unknown-name handling flags
// -------------------------------------------------------------------------

static void
test_unknown_name_flags (void)
{
	static char const *const names[] = { "NaN", "Inf", "Infinity" };
	ParserFixture *f = fixture_new ();
	GnmParseError perr;
	unsigned i;

	// With UNKNOWN_NAMES_ARE_STRINGS the spellings become plain strings,
	// never numbers.
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		GnmExprTop const *texpr = parse_with_flags
			(f, names[i], GNM_EXPR_PARSE_UNKNOWN_NAMES_ARE_STRINGS,
			 &perr);
		GnmValue const *value;

		g_assert_nonnull (texpr);
		value = gnm_expr_top_get_constant (texpr);
		g_assert_nonnull (value);
		g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
		g_assert_cmpstr (value_peek_string (value), ==, names[i]);

		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);
	}

	// With UNKNOWN_NAMES_ARE_INVALID they must be rejected.
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		parse_must_fail_with_flags (f, names[i],
					    GNM_EXPR_PARSE_UNKNOWN_NAMES_ARE_INVALID);

	// With neither flag they are just unknown names; still not numbers.
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		GnmExprTop const *texpr = parse_with_flags
			(f, names[i], GNM_EXPR_PARSE_DEFAULT, &perr);

		g_assert_nonnull (texpr);
		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);

		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Parse flags
// -------------------------------------------------------------------------

static void
test_parse_flags (void)
{
	ParserFixture *f = fixture_new ();
	GnmParseError perr;
	GnmExprTop const *texpr;
	GnmCellRef const *ref;

	// The forced modes apply the parse-position offset, like plain
	// reference parsing does.
	f->pp.eval.col = 5;
	f->pp.eval.row = 7;

	assert_cellref_with_flags (f, "C42",
				   GNM_EXPR_PARSE_FORCE_ABSOLUTE_REFERENCES,
				   2, 41, FALSE, FALSE);
	assert_cellref_with_flags (f, "$C$42",
				   GNM_EXPR_PARSE_FORCE_ABSOLUTE_REFERENCES,
				   2, 41, FALSE, FALSE);
	assert_cellref_with_flags (f, "$C$42",
				   GNM_EXPR_PARSE_FORCE_RELATIVE_REFERENCES,
				   2 - 5, 41 - 7, TRUE, TRUE);
	assert_cellref_with_flags (f, "C42",
				   GNM_EXPR_PARSE_FORCE_RELATIVE_REFERENCES,
				   2 - 5, 41 - 7, TRUE, TRUE);

	// Both endpoints of a range are converted.
	assert_range_with_flags (f, "A1:B2",
				 GNM_EXPR_PARSE_FORCE_ABSOLUTE_REFERENCES,
				 0, 0, 1, 1, FALSE, FALSE);
	assert_range_with_flags (f, "$A$1:$B$2",
				 GNM_EXPR_PARSE_FORCE_RELATIVE_REFERENCES,
				 0 - 5, 0 - 7, 1 - 5, 1 - 7, TRUE, TRUE);

	texpr = parse_with_flags (f, "A1",
				  GNM_EXPR_PARSE_FORCE_EXPLICIT_SHEET_REFERENCES,
				  &perr);
	g_assert_nonnull (texpr);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert_nonnull (ref);
	g_assert (ref->sheet == f->sheet);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	// Without the flag multiple expressions are an error; with it they
	// become a set expression.
	texpr = parse_with_flags (f, "1,2",
				  GNM_EXPR_PARSE_PERMIT_MULTIPLE_EXPRESSIONS,
				  &perr);
	g_assert_nonnull (texpr);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Round-trip property: parse -> print -> parse must be stable and equal.
// -------------------------------------------------------------------------

static void
test_roundtrip (void)
{
	static char const *const exprs[] = {
		"1+2*3",
		"(1+2)*3",
		"2^3^2",
		"SUM(A1:B2,3)",
		"IF(A1>0,\"yes\",\"no\")",
		"$A$1+B$2",
		"K:Z",
		"$K:$Z",
		"50%",
		"\"a\"&\"b\"",
		"((1))",
		"1<2",
		"SUM(1,)"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (exprs); i++) {
		GnmExprTop const *first = parse_ok (f, exprs[i]);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second;
		char *text2;

		g_assert_nonnull (text);
		second = parse_ok (f, text);
		g_assert_nonnull (second);

		if (!gnm_expr_top_equal (first, second)) {
			g_test_message ("Round-trip changed \"%s\": printed \"%s\".",
					exprs[i], text);
		}
		g_assert (gnm_expr_top_equal (first, second));

		text2 = gnm_expr_top_as_string (second, &f->pp,
						gnm_conventions_default);
		g_assert_cmpstr (text, ==, text2);

		g_free (text2);
		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Function calls and string literals (chunk 1)
// -------------------------------------------------------------------------

static void
test_function_calls (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;

	// Function names are case insensitive.
	assert_eval_number (f, "sum(1,2,3)", 6);
	assert_eval_number (f, "Sum(1,2,3)", 6);

	// Whitespace is allowed after an opening parenthesis, after an
	// argument separator, before a closing parenthesis, around binary
	// operators, and at the end of the text.  (Space is the range
	// intersection operator, so it is not generally ignorable: leading
	// space and space before a separator are deliberately not tested.)
	assert_eval_number (f, "SUM( 1, 2, 3 ) ", 6);
	assert_eval_number (f, "1 + 2 * 3 ", 7);
	assert_eval_number (f, "( 1 + 2 ) * 3", 9);

	// Nested calls.
	assert_eval_number (f, "SUM(1,SUM(2,3),MAX(4,5))", 11);
	assert_eval_number (f, "ABS(-3)", 3);
	assert_eval_number (f, "ABS(-3)+ABS(4)", 7);

	// The tree for a function call has the right shape.
	texpr = parse_ok (f, "SUM(1,2,3)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "PI()");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 0);
	gnm_expr_top_unref (texpr);

	// Unknown functions parse (as placeholders) but evaluate to #NAME?.
	texpr = parse_ok (f, "NO_SUCH_FUNCTION(1)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	gnm_expr_top_unref (texpr);

	// Malformed calls.
	parse_must_fail (f, "SUM(1,2");
	parse_must_fail (f, "SUM(1,2))");
	parse_must_fail (f, "SUM(1 2)");
	parse_must_fail (f, "SUM(,,");

	fixture_free (f);
}

static void
test_strings (void)
{
	ParserFixture *f = fixture_new ();

	// In the native syntax a backslash escapes the next character.
	assert_eval_string (f, "\"a\\\"b\"", "a\"b");
	assert_eval_string (f, "\"\\\"\"", "\"");
	assert_eval_string (f, "\"a\\\\b\"", "a\\b");
	assert_eval_string (f, "\"\\\\\"", "\\");

	// A doubled quote is the Excel/ODF convention and is not an escape
	// here: it ends the string and starts another, which is not valid.
	parse_must_fail (f, "\"a\"\"b\"");
	parse_must_fail (f, "\"\"\"\"");

	// Operators and brackets inside strings are not operators.
	assert_eval_string (f, "\"1+2\"", "1+2");
	assert_eval_string (f, "\"(\"", "(");
	assert_eval_string (f, "\"A1:B2\"", "A1:B2");
	assert_eval_string (f, "\"a,b\"", "a,b");
	assert_eval_string (f, "\" padded \"", " padded ");

	// Concatenation chains.
	assert_eval_string (f, "\"a\"&\"b\"&\"c\"", "abc");
	assert_eval_string (f, "\"x\"&1", "x1");

	// Printing re-escapes quotes and backslashes so that the text parses
	// back to the same string.
	{
		GnmExprTop const *first = parse_ok (f, "\"a\\\"b\\\\c\"");
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second = parse_ok (f, text);

		g_assert (gnm_expr_top_equal (first, second));
		g_free (text);
		gnm_expr_top_unref (second);
		gnm_expr_top_unref (first);
	}

	// Non-ASCII text survives.
	assert_eval_string (f, "\"\xc3\xa6\xc3\xb8\xc3\xa5\"", "\xc3\xa6\xc3\xb8\xc3\xa5");

	// Unterminated strings.
	parse_fails (f, "\"abc", PERR_MISSING_CLOSING_QUOTE);
	// An escaped quote does not terminate the string.
	parse_fails (f, "\"abc\\\"", PERR_MISSING_CLOSING_QUOTE);
	parse_fails (f, "1&\"abc", PERR_MISSING_CLOSING_QUOTE);

	fixture_free (f);
}

static void
test_error_literals (void)
{
	ParserFixture *f = fixture_new ();
	int e;

	// Every standard error must parse from its (untranslated) name to the
	// matching error value, and print back as that name.  Letter case is
	// not exercised: the lexer keeps the text as written, so "#null!" is a
	// custom error rather than #NULL!.
	for (e = 0; e < GNM_ERROR_UNKNOWN; e++) {
		char const *name = value_error_name ((GnmStdError)e, FALSE);
		GnmExprTop const *texpr;
		GnmValue const *value;
		char *printed;

		// #GETTING_DATA is an internal "pending" marker, not something
		// that can be written in a formula.
		if (e == GNM_ERROR_GETTING_DATA)
			continue;

		g_assert_nonnull (name);
		texpr = parse_ok (f, name);
		value = gnm_expr_top_get_constant (texpr);

		g_assert_nonnull (value);
		g_assert_cmpint (value->v_any.type, ==, VALUE_ERROR);
		g_assert_cmpint (value_error_classify (value), ==, e);

		printed = gnm_expr_top_as_string (texpr, &f->pp,
						  gnm_conventions_default);
		g_assert_cmpstr (printed, ==, name);
		g_free (printed);
		gnm_expr_top_unref (texpr);
	}

	// Unknown error names are accepted as custom error values, and the
	// printed form must parse back to the same thing.
	{
		GnmExprTop const *first = parse_ok (f, "#NOSUCHERROR!");
		GnmValue const *value = gnm_expr_top_get_constant (first);
		char *text;
		GnmExprTop const *second;

		g_assert_nonnull (value);
		g_assert_cmpint (value->v_any.type, ==, VALUE_ERROR);
		g_assert_cmpint (value_error_classify (value), ==,
				 GNM_ERROR_UNKNOWN);
		text = gnm_expr_top_as_string (first, &f->pp,
					       gnm_conventions_default);
		second = parse_ok (f, text);
		g_assert (gnm_expr_top_equal (first, second));
		g_free (text);
		gnm_expr_top_unref (second);
		gnm_expr_top_unref (first);
	}

	// A broken sheet reference parses as the #REF! error.
	{
		GnmExprTop const *texpr = parse_ok (f, "Sheet1!#REF!");

		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
		g_assert_cmpint
			(value_error_classify (gnm_expr_top_get_constant (texpr)),
			 ==, GNM_ERROR_REF);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Operators (chunk 2).  These look at the shape of the parse tree, not at
// what the expressions evaluate to; evaluation is tested elsewhere.
// -------------------------------------------------------------------------

//
// Render the operator structure of an expression as an S-expression, e.g.
// "1+2*3" becomes "(+ 1 (* 2 3))".  Anything that is not an operator
// (constants, references, function calls, ...) is rendered as text.
//
static void
shape_append (ParserFixture *f, GString *s, GnmExpr const *expr)
{
	char const *sym = NULL;
	GnmExprOp op = gnm_expr_get_oper (expr);

	switch (op) {
	case GNM_EXPR_OP_EQUAL:		sym = "="; break;
	case GNM_EXPR_OP_GT:		sym = ">"; break;
	case GNM_EXPR_OP_LT:		sym = "<"; break;
	case GNM_EXPR_OP_GTE:		sym = ">="; break;
	case GNM_EXPR_OP_LTE:		sym = "<="; break;
	case GNM_EXPR_OP_NOT_EQUAL:	sym = "<>"; break;
	case GNM_EXPR_OP_ADD:		sym = "+"; break;
	case GNM_EXPR_OP_SUB:		sym = "-"; break;
	case GNM_EXPR_OP_MULT:		sym = "*"; break;
	case GNM_EXPR_OP_DIV:		sym = "/"; break;
	case GNM_EXPR_OP_EXP:		sym = "^"; break;
	case GNM_EXPR_OP_CAT:		sym = "&"; break;
	case GNM_EXPR_OP_INTERSECT:	sym = "isect"; break;
	case GNM_EXPR_OP_RANGE_CTOR:	sym = "range"; break;
	default:
		break;
	}

	if (sym != NULL) {
		g_string_append_printf (s, "(%s ", sym);
		shape_append (f, s, gnm_expr_get_binary_l (expr));
		g_string_append_c (s, ' ');
		shape_append (f, s, gnm_expr_get_binary_r (expr));
		g_string_append_c (s, ')');
		return;
	}

	switch (op) {
	case GNM_EXPR_OP_PAREN:		sym = "paren"; break;
	case GNM_EXPR_OP_UNARY_NEG:	sym = "neg"; break;
	case GNM_EXPR_OP_UNARY_PLUS:	sym = "plus"; break;
	case GNM_EXPR_OP_PERCENTAGE:	sym = "%"; break;
	default:
		break;
	}

	if (sym != NULL) {
		g_string_append_printf (s, "(%s ", sym);
		shape_append (f, s, gnm_expr_get_unary (expr));
		g_string_append_c (s, ')');
		return;
	}

	{
		char *text = gnm_expr_as_string (expr, &f->pp,
						 gnm_conventions_default);
		g_string_append (s, text);
		g_free (text);
	}
}

static char *
shape_of_using (ParserFixture *f, char const *text,
		GnmConventions const *convs)
{
	GnmExprTop const *texpr = parse_ok_using (f, text, convs);
	GString *s = g_string_new (NULL);

	shape_append (f, s, texpr->expr);
	gnm_expr_top_unref (texpr);
	return g_string_free (s, FALSE);
}

static char *
shape_of (ParserFixture *f, char const *text)
{
	return shape_of_using (f, text, gnm_conventions_default);
}

static void
assert_shape_using (ParserFixture *f, char const *text, char const *expected,
		    GnmConventions const *convs)
{
	char *shape = shape_of_using (f, text, convs);

	if (strcmp (shape, expected) != 0)
		g_test_message ("\"%s\" has shape %s, expected %s.",
				text, shape, expected);
	g_assert_cmpstr (shape, ==, expected);
	g_free (shape);
}

static void
assert_shape (ParserFixture *f, char const *text, char const *expected)
{
	assert_shape_using (f, text, expected, gnm_conventions_default);
}

static void
assert_same_shape (ParserFixture *f, char const *text_a, char const *text_b)
{
	char *a = shape_of (f, text_a);
	char *b = shape_of (f, text_b);

	if (strcmp (a, b) != 0)
		g_test_message ("\"%s\" has shape %s but \"%s\" has shape %s.",
				text_a, a, text_b, b);
	g_assert_cmpstr (a, ==, b);
	g_free (a);
	g_free (b);
}

static void
test_binary_precedence (void)
{
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		// Multiplicative above additive.
		{ "1+2*3",	"(+ 1 (* 2 3))" },
		{ "1*2+3",	"(+ (* 1 2) 3)" },
		{ "1-2/3",	"(- 1 (/ 2 3))" },

		// Same level: left associative, no matter the mix.
		{ "1-2+3",	"(+ (- 1 2) 3)" },
		{ "1+2-3",	"(- (+ 1 2) 3)" },
		{ "1-2-3",	"(- (- 1 2) 3)" },
		{ "8/2/2",	"(/ (/ 8 2) 2)" },
		{ "2*3/4",	"(/ (* 2 3) 4)" },
		{ "2/3*4",	"(* (/ 2 3) 4)" },

		// Exponentiation above multiplication.
		{ "2*3^4",	"(* 2 (^ 3 4))" },
		{ "2^3*4",	"(* (^ 2 3) 4)" },

		// Exponentiation is right associative.
		{ "2^3^2",	"(^ 2 (paren (^ 3 2)))" },

		// Concatenation is *below* addition.
		{ "1+2&3",	"(& (+ 1 2) 3)" },
		{ "1&2+3",	"(& 1 (+ 2 3))" },
		{ "1*2&3*4",	"(& (* 1 2) (* 3 4))" },
		{ "1&2&3",	"(& (& 1 2) 3)" },

		// Comparisons are below everything else and left
		// associative.
		{ "1&2=3",	"(= (& 1 2) 3)" },
		{ "1=2&3",	"(= 1 (& 2 3))" },
		{ "1+2<3*4",	"(< (+ 1 2) (* 3 4))" },
		{ "1<2<3",	"(< (< 1 2) 3)" },
		{ "1=2<>3",	"(<> (= 1 2) 3)" },
		{ "1<=2>=3",	"(>= (<= 1 2) 3)" },
		{ "1>2<3",	"(< (> 1 2) 3)" },

		// Parentheses override all of it, and stay in the tree.
		{ "(1+2)*3",	"(* (paren (+ 1 2)) 3)" },
		{ "1-(2-3)",	"(- 1 (paren (- 2 3)))" },
		{ "1<(2<3)",	"(< 1 (paren (< 2 3)))" }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	fixture_free (f);
}

static void
test_unary_precedence (void)
{
	// References are used so that the sign is not folded into a
	// numeric constant.
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		{ "-A1",	"(neg A1)" },
		{ "+A1",	"(plus A1)" },
		{ "--A1",	"(neg (neg A1))" },
		{ "+-A1",	"(plus (neg A1))" },
		{ "-+A1",	"(neg (plus A1))" },

		// Unary signs bind tighter than any binary operator ...
		{ "-A1*2",	"(* (neg A1) 2)" },
		{ "-A1+2",	"(+ (neg A1) 2)" },
		{ "-A1&2",	"(& (neg A1) 2)" },
		{ "-A1=2",	"(= (neg A1) 2)" },

		// ... including exponentiation, in which case the parser
		// adds explicit parentheses.
		{ "-A1^2",	"(^ (paren (neg A1)) 2)" },
		{ "+A1^2",	"(^ (paren (plus A1)) 2)" },
		{ "2^-A1",	"(^ 2 (neg A1))" },

		// The same with constants, where the sign is folded in.
		{ "-2^2",	"(^ (paren -2) 2)" },
		{ "-(2^2)",	"(neg (paren (^ 2 2)))" },

		// A sign directly after a binary operator is a sign.
		{ "1+-A1",	"(+ 1 (neg A1))" },
		{ "1--A1",	"(- 1 (neg A1))" },
		{ "1*-A1",	"(* 1 (neg A1))" },
		{ "1++A1",	"(+ 1 (plus A1))" },

		// Percent is postfix, binds tighter than exponentiation but
		// looser than a unary sign.
		{ "A1%",	"(% A1)" },
		{ "A1%%",	"(% (% A1))" },
		{ "-A1%",	"(% (neg A1))" },
		{ "A1%^2",	"(^ (% A1) 2)" },
		{ "2^A1%",	"(^ 2 (% A1))" },
		{ "1+A1%",	"(+ 1 (% A1))" },
		{ "A1%*2",	"(* (% A1) 2)" },

		// A minus sign is folded into the constant; a plus is not.
		{ "-5",		"-5" },
		{ "+5",		"(plus 5)" }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	fixture_free (f);
}

static void
test_intersection_and_space (void)
{
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		// Space is the intersection operator ...
		{ "A1:B2 B2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1:B2  B2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1:B2\tB2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1 B1",		"(isect A1 B1)" },

		// ... left associative ...
		{ "A1:B2 B2:C3 C3:D4",
		  "(isect (isect A1:B2 B2:C3) C3:D4)" },

		// ... and tighter than every arithmetic operator.
		{ "A1:B2 B2:C3+1",	"(+ (isect A1:B2 B2:C3) 1)" },
		{ "1+A1:B2 B2:C3",	"(+ 1 (isect A1:B2 B2:C3))" },
		{ "-A1:B2 B2:C3",	"(neg (isect A1:B2 B2:C3))" },
		{ "A1:B2 B2:C3%",	"(% (isect A1:B2 B2:C3))" },
		{ "A1:B2 B2:C3=1",	"(= (isect A1:B2 B2:C3) 1)" },

		// Space next to a binary operator is not an intersection,
		// even when the operator could also be a sign.
		{ "A1 + B1",		"(+ A1 B1)" },
		{ "A1 - B1",		"(- A1 B1)" },
		{ "A1 -B1",		"(- A1 B1)" },
		{ "A1 *B1",		"(* A1 B1)" },
		{ "A1 <B1",		"(< A1 B1)" },
		{ "A1 &B1",		"(& A1 B1)" },
		{ "A1 ^2",		"(^ A1 2)" },
		{ "A1 %",		"(% A1)" },
		{ "(A1 )",		"(paren A1)" },
		{ "( A1)",		"(paren A1)" }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	fixture_free (f);
}

static void
test_range_ctor_and_sets (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmExpr const *expr;

	// A range with a computed endpoint is a range constructor.
	texpr = parse_ok (f, "A1:INDEX(A1:A5,2)");
	expr = texpr->expr;
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_RANGE_CTOR);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_l (expr)), ==,
			 GNM_EXPR_OP_CELLREF);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_r (expr)), ==,
			 GNM_EXPR_OP_FUNCALL);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "INDEX(A1:A5,1):B2");
	expr = texpr->expr;
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_RANGE_CTOR);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_l (expr)), ==,
			 GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_r (expr)), ==,
			 GNM_EXPR_OP_CELLREF);
	gnm_expr_top_unref (texpr);

	// Two plain endpoints are a plain range, not a constructor.
	texpr = parse_ok (f, "A1:B2");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
	gnm_expr_top_unref (texpr);

	// A parenthesized comma list is a set (a union of references).
	texpr = parse_ok (f, "(A1,B2,C3)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	// Parenthesized ranges still count as references.
	texpr = parse_ok (f, "((A1:A2),B1:B2)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "(A1:A2) (B1:B2)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_INTERSECT);
	gnm_expr_top_unref (texpr);

	{
		GnmExprTop const *paren = parse_ok (f, "((A1))");

		g_assert (gnm_expr_is_rangeref (paren->expr));
		gnm_expr_top_unref (paren);

		paren = parse_ok (f, "((1+2))");
		g_assert (!gnm_expr_is_rangeref (paren->expr));
		gnm_expr_top_unref (paren);
	}

	// Inside a call, the comma separates arguments ...
	texpr = parse_ok (f, "SUM(A1,B2)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	// ... unless it is in extra parentheses, which makes one set
	// argument.
	texpr = parse_ok (f, "SUM((A1,B2))");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	g_assert_cmpint (gnm_expr_get_oper (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->func.argv[0]->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

// Parse @text and require a call of the function @name with @argc args.
static GnmExprTop const *
parse_funcall (ParserFixture *f, char const *text, char const *name, int argc)
{
	GnmExprTop const *texpr = parse_ok (f, text);

	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert (gnm_expr_get_func_def (texpr->expr) ==
		  gnm_func_lookup (name, NULL));
	g_assert_cmpint (texpr->expr->func.argc, ==, argc);
	return texpr;
}

static void
test_unicode_operators (void)
{
	static struct {
		gunichar uc;
		char const *ascii_text;
		char const *unicode_text;	// %s stands for the operator
	} const cases[] = {
		{ UNICODE_NOT_EQUAL_TO_C,		"A1<>B1", "A1%sB1" },
		{ UNICODE_LESS_THAN_OR_EQUAL_TO_C,	"A1<=B1", "A1%sB1" },
		{ UNICODE_GREATER_THAN_OR_EQUAL_TO_C,	"A1>=B1", "A1%sB1" },
		{ UNICODE_MINUS_SIGN_C,			"A1-B1",  "A1%sB1" },
		{ UNICODE_DIVISION_SLASH_C,		"A1/B1",  "A1%sB1" }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;
	char utf8[8];
	GnmExprTop const *texpr;
	GnmExpr const *expr;
	char *text;

	// The Unicode spellings are the same operators as the ASCII ones,
	// and print back in the ASCII form.
	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		GnmExprTop const *uni, *asc;
		char *printed_uni, *printed_asc;

		utf8[g_unichar_to_utf8 (cases[i].uc, utf8)] = 0;
		text = g_strdup_printf (cases[i].unicode_text, utf8);

		assert_same_shape (f, text, cases[i].ascii_text);

		uni = parse_ok (f, text);
		asc = parse_ok (f, cases[i].ascii_text);
		g_assert (gnm_expr_top_equal (uni, asc));
		printed_uni = gnm_expr_top_as_string (uni, &f->pp,
						      gnm_conventions_default);
		printed_asc = gnm_expr_top_as_string (asc, &f->pp,
						      gnm_conventions_default);
		g_assert_cmpstr (printed_uni, ==, printed_asc);
		g_free (printed_uni);
		g_free (printed_asc);
		gnm_expr_top_unref (asc);
		gnm_expr_top_unref (uni);
		g_free (text);
	}

	// Logical operators are sugar for calls of NOT, AND and OR.
	utf8[g_unichar_to_utf8 (UNICODE_LOGICAL_NOT_C, utf8)] = 0;
	text = g_strdup_printf ("%sA1", utf8);
	texpr = parse_funcall (f, text, "NOT", 1);
	g_assert_cmpint (gnm_expr_get_oper (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_CELLREF);
	gnm_expr_top_unref (texpr);
	g_free (text);

	utf8[g_unichar_to_utf8 (UNICODE_LOGICAL_AND_C, utf8)] = 0;
	text = g_strdup_printf ("A1%sB1", utf8);
	texpr = parse_funcall (f, text, "AND", 2);
	gnm_expr_top_unref (texpr);
	g_free (text);

	// They are left associative on the same level.
	text = g_strdup_printf ("A1%sB1%sC1", utf8, utf8);
	texpr = parse_funcall (f, text, "AND", 2);
	expr = texpr->expr;
	g_assert_cmpint (gnm_expr_get_oper (expr->func.argv[0]), ==,
			 GNM_EXPR_OP_FUNCALL);
	g_assert (gnm_expr_get_func_def (expr->func.argv[0]) ==
		  gnm_func_lookup ("AND", NULL));
	g_assert_cmpint (gnm_expr_get_oper (expr->func.argv[1]), ==,
			 GNM_EXPR_OP_CELLREF);
	gnm_expr_top_unref (texpr);
	g_free (text);

	{
		char or_utf8[8];
		or_utf8[g_unichar_to_utf8 (UNICODE_LOGICAL_OR_C, or_utf8)] = 0;

		text = g_strdup_printf ("A1%sB1", or_utf8);
		texpr = parse_funcall (f, text, "OR", 2);
		gnm_expr_top_unref (texpr);
		g_free (text);

		text = g_strdup_printf ("A1%sB1%sC1", utf8, or_utf8);
		texpr = parse_funcall (f, text, "OR", 2);
		g_assert (gnm_expr_get_func_def (texpr->expr->func.argv[0]) ==
			  gnm_func_lookup ("AND", NULL));
		gnm_expr_top_unref (texpr);
		g_free (text);
	}

	fixture_free (f);
}

static void
test_invalid_operators (void)
{
	static char const *const bad[] = {
		// Operators from other languages are not operators here.
		"1==2", "1!=2", "1&&2", "1||2", "!TRUE", "1<<2", "1>>2",
		"1**2",

		// Misordered comparison operators.
		"1=>2", "1=<2", "1><2",

		// Missing operands.
		"1+", "1-", "1*", "1/", "1^", "1&", "1<", "1<=", "1<>",
		"*2", "/2", "^2", "&2", "<2", "=2", ">=2", "<>2",
		"+", "-", "%", "*",
		"1*/2", "1^*2", "1&*2",

		// Empty or misplaced parentheses.
		"()", "(+)", "(1+)", "(*2)", "1()", "(1)(2)"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		parse_must_fail (f, bad[i]);

	fixture_free (f);
}

static void
test_roundtrip_operators (void)
{
	static char const *const exprs[] = {
		"1+2*3", "(1+2)*3", "1-(2-3)", "(1-2)-3", "1-(2+3)",
		"1&2+3", "(1&2)+3", "1+2&3", "1&2=3", "1&(2=3)",
		"1<2<3", "1<(2<3)", "(1<2)<3",
		"1<>2", "1<=2", "1>=2", "1=2",
		"-A1", "+A1", "-(-A1)",
		"-A1^2", "(-A1)^2", "-(A1^2)", "2^-A1", "2^(-A1)",
		"A1%", "(A1%)%", "-A1%", "-(A1%)", "A1%^2", "2^A1%",
		"1+-A1", "1--A1", "1*-A1", "1++A1",
		"2^3^4", "(2^3)^4", "2^(3^4)",
		"A1:B2 B2:C3", "A1:B2 B2:C3 C3:D4", "1+A1:B2 B2:C3",
		"(A1:B2 B2:C3)+1", "-A1:B2 B2:C3",
		"A1:INDEX(A1:A5,2)", "INDEX(A1:A5,1):B2",
		"(A1,B2,C3)", "SUM((A1,B2))", "SUM(A1,B2)"
	};
	// The printer parenthesizes a sign applied directly to another sign,
	// and a percent applied directly to another percent, so the first
	// print of these is a normalization and the reparsed tree has an
	// extra parenthesis node.  What must hold is that the printed form
	// is then stable.
	static char const *const stacked_signs[] = {
		"--A1", "+-A1", "-+A1", "++A1", "---A1", "A1%%", "A1%%%"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (exprs); i++) {
		GnmExprTop const *first = parse_ok (f, exprs[i]);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second = parse_ok (f, text);
		char *text2;

		if (!gnm_expr_top_equal (first, second))
			g_test_message ("Round-trip changed \"%s\": "
					"printed \"%s\".", exprs[i], text);
		g_assert (gnm_expr_top_equal (first, second));

		// The printed form is a fixed point.
		text2 = gnm_expr_top_as_string (second, &f->pp,
						gnm_conventions_default);
		g_assert_cmpstr (text, ==, text2);

		g_free (text2);
		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	for (i = 0; i < G_N_ELEMENTS (stacked_signs); i++) {
		GnmExprTop const *first = parse_ok (f, stacked_signs[i]);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second = parse_ok (f, text);
		char *text2 = gnm_expr_top_as_string (second, &f->pp,
						      gnm_conventions_default);

		if (strcmp (text, text2) != 0)
			g_test_message ("Printing \"%s\" gives \"%s\", which "
					"prints as \"%s\".",
					stacked_signs[i], text, text2);
		g_assert_cmpstr (text, ==, text2);

		g_free (text2);
		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Array literals (chunk 3)
// -------------------------------------------------------------------------

// Parse @text, which must be an array literal, and return its value.  The
// value belongs to @texpr, which the caller releases.
static GnmValue const *
parse_array (ParserFixture *f, char const *text, GnmExprTop const **ptexpr)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue const *v;

	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
	v = gnm_expr_top_get_constant (texpr);
	g_assert_nonnull (v);
	g_assert_cmpint (v->v_any.type, ==, VALUE_ARRAY);
	*ptexpr = texpr;
	return v;
}

// The evaluation position matching the fixture's parse position.
static GnmEvalPos const *
fixture_ep (ParserFixture *f, GnmEvalPos *ep)
{
	return eval_pos_init_pos (ep, f->pp.sheet, &f->pp.eval);
}

static GnmValue const *
array_elem (ParserFixture *f, GnmValue const *v, int x, int y)
{
	GnmEvalPos ep;
	return value_area_get_x_y (v, x, y, fixture_ep (f, &ep));
}

static int
array_width (ParserFixture *f, GnmValue const *v)
{
	GnmEvalPos ep;
	return value_area_get_width (v, fixture_ep (f, &ep));
}

static int
array_height (ParserFixture *f, GnmValue const *v)
{
	GnmEvalPos ep;
	return value_area_get_height (v, fixture_ep (f, &ep));
}

static void
test_array_dimensions (void)
{
	// Columns are separated by "," and rows by ";".
	static struct {
		char const *text;
		int width, height;
	} const cases[] = {
		{ "{1}",		1, 1 },
		{ "{1,2,3}",		3, 1 },
		{ "{1;2;3}",		1, 3 },
		{ "{1,2;3,4}",		2, 2 },
		{ "{1,2;3,4;5,6}",	2, 3 },
		{ "{1,2,3;4,5,6}",	3, 2 },
		// Blanks after separators are skipped.
		{ "{1, 2; 3, 4}",	2, 2 }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		GnmExprTop const *texpr;
		GnmValue const *v = parse_array (f, cases[i].text, &texpr);

		if (array_width (f, v) != cases[i].width ||
		    array_height (f, v) != cases[i].height)
			g_test_message ("Wrong size for \"%s\".", cases[i].text);
		g_assert_cmpint (array_width (f, v), ==, cases[i].width);
		g_assert_cmpint (array_height (f, v), ==, cases[i].height);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

static void
test_array_elements (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmValue const *v;
	int x, y;

	// Elements land in the right place: x is the column, y the row.
	v = parse_array (f, "{1,2,3;4,5,6}", &texpr);
	for (y = 0; y < 2; y++) {
		for (x = 0; x < 3; x++) {
			GnmValue const *e = array_elem (f, v, x, y);
			g_assert_cmpint (e->v_any.type, ==, VALUE_FLOAT);
			g_assert_cmpfloat (value_get_as_float (e), ==,
					   1 + x + 3 * y);
		}
	}
	gnm_expr_top_unref (texpr);

	// Elements can be of different types.
	v = parse_array (f, "{1,\"a\",TRUE,#N/A}", &texpr);
	g_assert_cmpint (array_elem (f, v, 0, 0)->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpint (array_elem (f, v, 1, 0)->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 1, 0)), ==, "a");
	g_assert_cmpint (array_elem (f, v, 2, 0)->v_any.type, ==, VALUE_BOOLEAN);
	g_assert (value_get_as_checked_bool (array_elem (f, v, 2, 0)));
	g_assert_cmpint (array_elem (f, v, 3, 0)->v_any.type, ==, VALUE_ERROR);
	g_assert_cmpint (value_error_classify (array_elem (f, v, 3, 0)), ==,
			 GNM_ERROR_NA);
	gnm_expr_top_unref (texpr);

	// A quoted element stays text even when it looks like a value.
	v = parse_array (f, "{\"1\",\"TRUE\"}", &texpr);
	g_assert_cmpint (array_elem (f, v, 0, 0)->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 0, 0)), ==, "1");
	g_assert_cmpint (array_elem (f, v, 1, 0)->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 1, 0)), ==, "TRUE");
	gnm_expr_top_unref (texpr);

	// A sign in front of a number belongs to the number.
	v = parse_array (f, "{-1,+2,-0.5}", &texpr);
	g_assert_cmpfloat (value_get_as_float (array_elem (f, v, 0, 0)), ==, -1);
	g_assert_cmpfloat (value_get_as_float (array_elem (f, v, 1, 0)), ==, 2);
	g_assert_cmpfloat (value_get_as_float (array_elem (f, v, 2, 0)), ==, -0.5);
	gnm_expr_top_unref (texpr);

	// Separators and quotes inside strings are just text.
	v = parse_array (f, "{\"a,b\",\"c;d\"}", &texpr);
	g_assert_cmpint (array_width (f, v), ==, 2);
	g_assert_cmpint (array_height (f, v), ==, 1);
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 0, 0)), ==, "a,b");
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 1, 0)), ==, "c;d");
	gnm_expr_top_unref (texpr);

	v = parse_array (f, "{\"a\\\"b\"}", &texpr);
	g_assert_cmpstr (value_peek_string (array_elem (f, v, 0, 0)), ==, "a\"b");
	gnm_expr_top_unref (texpr);

	// Error values may be elements.
	v = parse_array (f, "{#DIV/0!,#N/A}", &texpr);
	g_assert_cmpint (value_error_classify (array_elem (f, v, 0, 0)), ==,
			 GNM_ERROR_DIV0);
	g_assert_cmpint (value_error_classify (array_elem (f, v, 1, 0)), ==,
			 GNM_ERROR_NA);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

static void
test_invalid_arrays (void)
{
	static char const *const rows_differ[] = {
		"{1,2;3}", "{1;2,3}", "{1,2,3;4,5}", "{1,2;3,4;5}",
		"{1;}", "{;1}"
	};
	// Empty arrays are rejected, as in Excel.
	static char const *const empty[] = {
		"{}", "{;}", "{;;}"
	};
	// Array elements must be literal constants.
	static char const *const not_constants[] = {
		"{1+2,3}", "{A1,B1}", "{SUM(1,2),3}", "{A1:B2}",
		"{{1,2},{3,4}}", "{(1),2}", "{1,2}{3,4}"
	};
	// Unbalanced or misplaced braces.
	static char const *const unbalanced[] = {
		"{1,2", "1,2}", "{1,2;", "{1,2;3,4", "}{", "}1,2{",
		"{1 2}", "{1;2,}}", "{{1,2}"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (rows_differ); i++)
		parse_fails (f, rows_differ[i], PERR_ASYMETRIC_ARRAY);
	for (i = 0; i < G_N_ELEMENTS (empty); i++)
		parse_fails (f, empty[i], PERR_INVALID_EMPTY);
	for (i = 0; i < G_N_ELEMENTS (not_constants); i++)
		parse_must_fail (f, not_constants[i]);
	for (i = 0; i < G_N_ELEMENTS (unbalanced); i++)
		parse_must_fail (f, unbalanced[i]);

	fixture_free (f);
}

static void
test_arrays_in_expressions (void)
{
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		{ "{1,2}+1",		"(+ {1,2} 1)" },
		{ "1+{1,2}",		"(+ 1 {1,2})" },
		{ "{1,2}*{3,4}",	"(* {1,2} {3,4})" },
		{ "{1,2;3,4}^2",	"(^ {1,2;3,4} 2)" },
		{ "{1,2}&\"x\"",	"(& {1,2} \"x\")" },
		{ "{1,2}=3",		"(= {1,2} 3)" },
		{ "-{1,2}",		"(neg {1,2})" },
		{ "+{1,2}",		"(plus {1,2})" },
		{ "{1,2}%",		"(% {1,2})" },
		{ "({1,2})",		"(paren {1,2})" },
		{ "{1,2}*2+{3,4}",	"(+ (* {1,2} 2) {3,4})" }
	};
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	// Arrays as function arguments.
	texpr = parse_ok (f, "SUM({1,2;3,4})");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	g_assert_cmpint (gnm_expr_get_oper (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_CONSTANT);
	gnm_expr_top_unref (texpr);

	// The commas inside braces are not argument separators.
	texpr = parse_ok (f, "SUM({1,2},{3,4})");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "SUM({1,2,3},4)");
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	// After the closing brace parsing is back to normal.
	texpr = parse_ok (f, "SUM({1,2},3,4)");
	g_assert_cmpint (texpr->expr->func.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

static void
test_roundtrip_arrays (void)
{
	static char const *const exprs[] = {
		"{1}", "{1,2,3}", "{1;2;3}", "{1,2;3,4}", "{1,2,3;4,5,6}",
		"{-1,2}", "{-1,+2}", "{1.5,-2.25,1e10}",
		"{\"a\",\"b\"}", "{\"a,b\",\"c;d\"}", "{\"a\\\"b\"}",
		"{\"a\\\\b\"}", "{\"\",\"x\"}", "{\"1\",\"TRUE\"}",
		"{TRUE,FALSE}", "{1,\"a\",TRUE,#N/A}", "{#DIV/0!;#VALUE!}",
		"{1,2}+{3,4}", "SUM({1,2;3,4},5)", "-{1,2}", "({1,2})"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (exprs); i++) {
		GnmExprTop const *first = parse_ok (f, exprs[i]);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second = parse_ok (f, text);
		char *text2;

		if (!gnm_expr_top_equal (first, second))
			g_test_message ("Round-trip changed \"%s\": "
					"printed \"%s\".", exprs[i], text);
		g_assert (gnm_expr_top_equal (first, second));

		text2 = gnm_expr_top_as_string (second, &f->pp,
						gnm_conventions_default);
		g_assert_cmpstr (text, ==, text2);

		g_free (text2);
		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Sheet references, 3D references and defined names (chunk 4)
// -------------------------------------------------------------------------

static Sheet *
fixture_add_sheet (ParserFixture *f, char const *name)
{
	Sheet *sheet = workbook_sheet_add (f->wb, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	if (name)
		g_object_set (sheet, "name", name, NULL);
	return sheet;
}

// Sheet1 (from fixture_new) plus Sheet2, Sheet3 and sheets whose names need
// quoting or look like something else.
static void
fixture_add_sheets (ParserFixture *f)
{
	fixture_add_sheet (f, NULL);		// Sheet2
	fixture_add_sheet (f, NULL);		// Sheet3
	fixture_add_sheet (f, "My Sheet");
	fixture_add_sheet (f, "It's");
	fixture_add_sheet (f, "2020");
	fixture_add_sheet (f, "A1");
	fixture_add_sheet (f, "R1C1");
	fixture_add_sheet (f, "Double\"Quoted");
	fixture_add_sheet (f, "42");
	fixture_add_sheet (f, "4x");
	fixture_add_sheet (f, "123");
	fixture_add_sheet (f, "A0");
	fixture_add_sheet (f, "A01");
	fixture_add_sheet (f, "IV65536");
	fixture_add_sheet (f, "Plain");
}

static Sheet *
sheet_named (ParserFixture *f, char const *name)
{
	Sheet *sheet = workbook_sheet_by_name (f->wb, name);
	g_assert_nonnull (sheet);
	return sheet;
}

// Define the name @name as @text, in the scope of @sheet (or the workbook
// when @sheet is NULL).
static GnmNamedExpr *
fixture_add_name (ParserFixture *f, Sheet *sheet,
		  char const *name, char const *text)
{
	GnmParsePos pp;
	GnmExprTop const *texpr;
	GnmNamedExpr *nexpr;
	char *err = NULL;

	parse_pos_init (&pp, f->wb, sheet, 0, 0);
	texpr = gnm_expr_parse_str (text, &pp, GNM_EXPR_PARSE_DEFAULT,
				    gnm_conventions_default, NULL);
	g_assert_nonnull (texpr);
	nexpr = expr_name_add (&pp, name, texpr, &err, NULL);
	g_assert_nonnull (nexpr);
	g_assert_null (err);
	return nexpr;
}

static GnmCellRef const *
parse_cellref (ParserFixture *f, char const *text, GnmExprTop const **ptexpr)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmCellRef const *ref = gnm_expr_top_get_cellref (texpr);

	g_assert_nonnull (ref);
	*ptexpr = texpr;
	return ref;
}

static void
test_sheet_names (void)
{
	static struct {
		char const *text;
		char const *sheet;
		int col, row;
	} const cases[] = {
		{ "Sheet1!A1",		"Sheet1",	0, 0 },
		{ "Sheet2!C3",		"Sheet2",	2, 2 },
		{ "Plain!B2",		"Plain",	1, 1 },
		// Quotes are optional when not needed.
		{ "'Plain'!B2",		"Plain",	1, 1 },
		{ "'Sheet1'!A1",	"Sheet1",	0, 0 },
		// A space needs quotes.
		{ "'My Sheet'!A1",	"My Sheet",	0, 0 },
		{ "'My Sheet'!$B$3",	"My Sheet",	1, 2 },
		// Quotes are escaped with a backslash ...
		{ "'It\\'s'!A1",	"It's",		0, 0 },
		// ... or, as Excel writes them, doubled.
		{ "'It''s'!A1",		"It's",		0, 0 },
		// Only apostrophes are doubled; double quotes need no escape.
		{ "'Double\"Quoted'!A1", "Double\"Quoted", 0, 0 },
		// An unquoted name may start with digits ...
		{ "42!A1",		"42",		0, 0 },
		{ "4x!A1",		"4x",		0, 0 },
		// ... and a digits-only name is quoted, as Excel writes it ...
		{ "'123'!A9",		"123",		0, 8 },
		// ... but stays usable unquoted too.
		{ "123!A9",		"123",		0, 8 },
		// Names that look like numbers or references.
		{ "'2020'!A1",		"2020",		0, 0 },
		{ "'A1'!B2",		"A1",		1, 1 },
		{ "'R1C1'!B2",		"R1C1",		1, 1 },
		// Sheet names are matched without regard to case.
		{ "plain!b2",		"Plain",	1, 1 },
		{ "PLAIN!B2",		"Plain",	1, 1 },
		{ "'my sheet'!A1",	"My Sheet",	0, 0 }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	fixture_add_sheets (f);

	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		GnmExprTop const *texpr;
		GnmCellRef const *ref = parse_cellref (f, cases[i].text, &texpr);

		if (ref->sheet != sheet_named (f, cases[i].sheet))
			g_test_message ("\"%s\" refers to the wrong sheet.",
					cases[i].text);
		g_assert (ref->sheet == sheet_named (f, cases[i].sheet));
		g_assert_cmpint (ref->col, ==, cases[i].col);
		g_assert_cmpint (ref->row, ==, cases[i].row);
		gnm_expr_top_unref (texpr);
	}

	// The sheet applies to both ends of a range.
	{
		GnmExprTop const *texpr = parse_ok (f, "'My Sheet'!A1:B2");
		GnmValue *range = gnm_expr_top_get_range (texpr);
		GnmRangeRef const *rr;

		g_assert_nonnull (range);
		rr = value_get_rangeref (range);
		g_assert (rr->a.sheet == sheet_named (f, "My Sheet"));
		g_assert (rr->b.sheet == NULL || rr->b.sheet == rr->a.sheet);
		g_assert_cmpint (rr->b.col, ==, 1);
		g_assert_cmpint (rr->b.row, ==, 1);
		value_release (range);
		gnm_expr_top_unref (texpr);
	}

	// A sheet name that looks like a reference must not stop the plain
	// range from parsing (a sheet "A1" exists here).
	assert_range (f, "A1:B2", 0, 0, 1, 1, TRUE, TRUE);

	// A reference without a sheet has none recorded.
	{
		GnmExprTop const *texpr;
		GnmCellRef const *ref = parse_cellref (f, "A1", &texpr);
		g_assert_null (ref->sheet);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

static void
test_invalid_sheet_refs (void)
{
	static char const *const unknown[] = {
		"NoSuch!A1", "'No Such'!A1", "'No Such'!A1:B2", "''!A1",
		// A space needs quotes, so this is the sheet "Sheet".
		"My Sheet!A1"
	};
	static char const *const bad[] = {
		// Missing pieces.
		"!A1", "Sheet1!", "'My Sheet'!", "Sheet1!Sheet1!A1",
		"Sheet1!!A1", "'Sheet1!A1",
		// A number followed by "." or an exponent is not a name.
		"1.!A1", "1e!A1"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	fixture_add_sheets (f);

	for (i = 0; i < G_N_ELEMENTS (unknown); i++)
		parse_fails (f, unknown[i], PERR_UNKNOWN_SHEET);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		parse_must_fail (f, bad[i]);

	// Out of range cells in a known sheet are not references.
	parse_must_fail (f, "Sheet1!A0");

	fixture_free (f);
}

static void
test_sheet_ref_printing (void)
{
	static struct {
		char const *text;
		gboolean quoted;
	} const cases[] = {
		{ "Sheet1!A1",		FALSE },
		{ "Plain!B2",		FALSE },
		{ "'Plain'!B2",		FALSE },
		{ "plain!b2",		FALSE },
		{ "'My Sheet'!A1",	TRUE },
		{ "'my sheet'!A1",	TRUE },
		{ "'It\\'s'!A1",	TRUE },
		{ "'Double\"Quoted'!A1", TRUE },
		{ "A0!A1",		FALSE },
		{ "'A01'!A1",		TRUE },
		{ "'123'!A1",		TRUE },
		{ "'IV65536'!A1",	TRUE },
		{ "'2020'!A1",		TRUE },
		{ "'A1'!B2",		TRUE }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	fixture_add_sheets (f);

	for (i = 0; i < G_N_ELEMENTS (cases); i++) {
		GnmExprTop const *first = parse_ok (f, cases[i].text);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second;

		// Sheet names that need quotes get them, and the others do
		// not.
		if ((text[0] == '\'') != cases[i].quoted)
			g_test_message ("\"%s\" printed as \"%s\".",
					cases[i].text, text);
		g_assert_cmpint (text[0] == '\'', ==, cases[i].quoted);

		// The sheet is printed under its own name, whatever the
		// spelling in the input.
		g_assert_nonnull (strchr (text, '!'));

		second = parse_ok (f, text);
		g_assert (gnm_expr_top_equal (first, second));

		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	// The same sheet spelled differently prints the same.
	{
		static char const *const same[] = {
			"Plain!B2", "'Plain'!B2", "plain!b2", "PLAIN!B2"
		};
		char *reference = NULL;

		for (i = 0; i < G_N_ELEMENTS (same); i++) {
			GnmExprTop const *texpr = parse_ok (f, same[i]);
			char *text = gnm_expr_top_as_string
				(texpr, &f->pp, gnm_conventions_default);

			if (reference == NULL)
				reference = text;
			else {
				g_assert_cmpstr (text, ==, reference);
				g_free (text);
			}
			gnm_expr_top_unref (texpr);
		}
		g_free (reference);
	}

	fixture_free (f);
}

static void
test_3d_references (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmValue *range;
	GnmRangeRef const *rr;

	fixture_add_sheets (f);

	// A single cell across several sheets is a range of sheets.
	texpr = parse_ok (f, "Sheet1:Sheet3!B2");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (rr->a.sheet == sheet_named (f, "Sheet1"));
	g_assert (rr->b.sheet == sheet_named (f, "Sheet3"));
	g_assert_cmpint (rr->a.col, ==, 1);
	g_assert_cmpint (rr->a.row, ==, 1);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert_cmpint (rr->b.row, ==, 1);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// Likewise for a block of cells.
	texpr = parse_ok (f, "Sheet1:Sheet3!A1:C4");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (rr->a.sheet == sheet_named (f, "Sheet1"));
	g_assert (rr->b.sheet == sheet_named (f, "Sheet3"));
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 2);
	g_assert_cmpint (rr->b.row, ==, 3);
	value_release (range);
	gnm_expr_top_unref (texpr);

	// A quoted sheet name can be the last sheet.
	texpr = parse_ok (f, "Sheet1:'My Sheet'!A1");
	range = gnm_expr_top_get_range (texpr);
	g_assert_nonnull (range);
	rr = value_get_rangeref (range);
	g_assert (rr->a.sheet == sheet_named (f, "Sheet1"));
	g_assert (rr->b.sheet == sheet_named (f, "My Sheet"));
	value_release (range);
	gnm_expr_top_unref (texpr);

	// "Sheet1!A1:Sheet3!B2" is the same as "Sheet1:Sheet3!A1:B2".
	{
		GnmExprTop const *a = parse_ok (f, "Sheet1!A1:Sheet3!B2");
		GnmExprTop const *b = parse_ok (f, "Sheet1:Sheet3!A1:B2");

		g_assert (gnm_expr_top_equal (a, b));
		gnm_expr_top_unref (b);
		gnm_expr_top_unref (a);
	}

	// Unknown sheets, or a 3D reference in a quoted lump.
	parse_must_fail (f, "Sheet1:NoSuch!A1");
	parse_must_fail (f, "NoSuch:Sheet3!A1");
	parse_must_fail (f, "'Sheet1:Sheet3'!A1");

	fixture_free (f);
}

static void
test_defined_names (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmNamedExpr *wb_name, *local_name;
	Sheet *other;

	fixture_add_sheets (f);
	other = sheet_named (f, "My Sheet");

	wb_name = fixture_add_name (f, NULL, "WbName", "Sheet1!$A$1:$B$2");
	local_name = fixture_add_name (f, f->sheet, "Local", "7");
	fixture_add_name (f, NULL, "Answer", "42");

	// A workbook level name.
	texpr = parse_ok (f, "WbName");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name == wb_name);
	g_assert (!expr_name_is_placeholder (texpr->expr->name.name));
	gnm_expr_top_unref (texpr);

	// A sheet level name, found from its own sheet ...
	texpr = parse_ok (f, "Local");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name == local_name);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "Sheet1!Local");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name == local_name);
	g_assert (texpr->expr->name.optional_scope == f->sheet);
	gnm_expr_top_unref (texpr);

	// ... but not from another sheet, whether that is the position of
	// the parse or the sheet written in front of the name.
	f->pp.sheet = other;
	texpr = parse_ok (f, "Local");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name != local_name);
	g_assert (expr_name_is_placeholder (texpr->expr->name.name));
	gnm_expr_top_unref (texpr);

	// Workbook level names are still visible there.
	texpr = parse_ok (f, "WbName");
	g_assert (texpr->expr->name.name == wb_name);
	gnm_expr_top_unref (texpr);
	f->pp.sheet = f->sheet;

	texpr = parse_ok (f, "'My Sheet'!Local");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name != local_name);
	g_assert (expr_name_is_placeholder (texpr->expr->name.name));
	g_assert (texpr->expr->name.optional_scope == other);
	gnm_expr_top_unref (texpr);

	// A sheet in front of a workbook level name does not hide it.
	texpr = parse_ok (f, "'My Sheet'!WbName");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name == wb_name);
	g_assert (texpr->expr->name.optional_scope == other);
	gnm_expr_top_unref (texpr);

	// "[]" explicitly names the workbook scope.
	texpr = parse_ok (f, "[]WbName");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (texpr->expr->name.name == wb_name);
	g_assert (texpr->expr->name.optional_wb_scope == f->wb);
	gnm_expr_top_unref (texpr);

	// Unknown names parse by default, as placeholders.
	texpr = parse_ok (f, "NoSuchName");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	g_assert (expr_name_is_placeholder (texpr->expr->name.name));
	gnm_expr_top_unref (texpr);

	// An unknown sheet in front of a known name is still an error.
	parse_fails (f, "NoSuch!WbName", PERR_UNKNOWN_SHEET);

	// A Print_Area name with inverted corners is normalized.
	{
		GnmRange *r;

		fixture_add_name (f, f->sheet, "Print_Area", "$B$5:$A$1");
		r = sheet_get_nominal_printarea (f->sheet);
		g_assert_nonnull (r);
		g_assert_cmpint (r->start.col, ==, 0);
		g_assert_cmpint (r->start.row, ==, 0);
		g_assert_cmpint (r->end.col, ==, 1);
		g_assert_cmpint (r->end.row, ==, 4);
		g_free (r);
	}

	fixture_free (f);
}

static void
test_shadowed_names (void)
{
	ParserFixture *f = fixture_new ();
	GnmNamedExpr *wb_dup, *local_dup, *wb_only;
	GnmExprTop const *first, *second;
	char *text;

	wb_dup = fixture_add_name (f, NULL, "Dup", "1");
	local_dup = fixture_add_name (f, f->sheet, "Dup", "2");
	wb_only = fixture_add_name (f, NULL, "WbOnly", "3");

	// The sheet level name shadows the workbook level one ...
	first = parse_ok (f, "Dup");
	g_assert (first->expr->name.name == local_dup);
	gnm_expr_top_unref (first);

	// ... unless "[]" asks for the workbook level one.
	first = parse_ok (f, "[]Dup");
	g_assert (first->expr->name.name == wb_dup);
	g_assert (wb_dup != local_dup);

	// Here the "[]" is needed, so the printer must keep it.
	text = gnm_expr_top_as_string (first, &f->pp, gnm_conventions_default);
	second = parse_ok (f, text);
	g_assert (second->expr->name.name == wb_dup);
	g_assert (gnm_expr_top_equal (first, second));
	g_assert_nonnull (strstr (text, "[]"));
	g_free (text);
	gnm_expr_top_unref (second);
	gnm_expr_top_unref (first);

	// When nothing is shadowed the "[]" is redundant and may be dropped,
	// but the printed text must mean the same name.
	first = parse_ok (f, "[]WbOnly");
	g_assert (first->expr->name.name == wb_only);
	text = gnm_expr_top_as_string (first, &f->pp, gnm_conventions_default);
	second = parse_ok (f, text);
	g_assert (second->expr->name.name == wb_only);
	g_free (text);
	gnm_expr_top_unref (second);
	gnm_expr_top_unref (first);

	fixture_free (f);
}

static void
test_names_in_expressions (void)
{
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		{ "Answer+1",		"(+ Answer 1)" },
		{ "-Answer",		"(neg Answer)" },
		{ "Answer%",		"(% Answer)" },
		{ "Answer^2",		"(^ Answer 2)" },
		{ "Answer=WbName",	"(= Answer WbName)" },
		{ "WbName A1",		"(isect WbName A1)" },
		{ "A1:B2 WbName",	"(isect A1:B2 WbName)" },
		{ "Sheet1!Local*2",	"(* Sheet1!Local 2)" }
	};
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	unsigned i;

	fixture_add_name (f, NULL, "WbName", "Sheet1!$A$1:$B$2");
	fixture_add_name (f, f->sheet, "Local", "7");
	fixture_add_name (f, NULL, "Answer", "42");

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	// As function arguments.
	texpr = parse_ok (f, "SUM(WbName,Answer)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	g_assert_cmpint (gnm_expr_get_oper (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_NAME);
	g_assert_cmpint (gnm_expr_get_oper (texpr->expr->func.argv[1]), ==,
			 GNM_EXPR_OP_NAME);
	gnm_expr_top_unref (texpr);

	// A name followed by a parenthesis is a function call, not a name.
	texpr = parse_ok (f, "Answer(1)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

static void
test_name_spelling (void)
{
	// Letters, digits and underscores, also non-ASCII letters.
	static char const *const valid[] = {
		"_under", "name_with_digits1", "MixedCase", "x", "A1B2",
		"\xc3\xa6\xc3\xb8\xc3\xa5"
	};
	// Digits first, punctuation, and spellings that are cell references
	// in R1C1 notation (those are reserved for names in A1 notation as
	// well).
	static char const *const invalid[] = {
		"1abc", "name.with.dots", "R1C1", "R2C3", "r1c1"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (valid); i++) {
		GnmExprTop const *texpr = parse_ok (f, valid[i]);
		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
		g_assert_cmpstr (expr_name_name (texpr->expr->name.name), ==,
				 valid[i]);
		gnm_expr_top_unref (texpr);
	}

	for (i = 0; i < G_N_ELEMENTS (invalid); i++)
		parse_must_fail (f, invalid[i]);

	fixture_free (f);
}

static char *last_wb_name;

static Workbook *
wb_lookup_record (G_GNUC_UNUSED GnmConventions const *convs,
		  Workbook *ref_wb, char const *name)
{
	g_free (last_wb_name);
	last_wb_name = g_strdup (name);
	return ref_wb;
}

static void
test_workbook_prefix (void)
{
	ParserFixture *f = fixture_new ();

	fixture_add_name (f, NULL, "WbName", "Sheet1!$A$1:$B$2");

	// There are no other workbooks to refer to.
	parse_fails (f, "[Book1]Sheet1!A1", PERR_UNKNOWN_WORKBOOK);
	parse_fails (f, "[Book1]WbName", PERR_UNKNOWN_WORKBOOK);
	parse_fails (f, "[Book1]", PERR_UNKNOWN_WORKBOOK);

	// "[]" is only for names.
	parse_must_fail (f, "[]");
	parse_must_fail (f, "[]Sheet1!A1");
	parse_must_fail (f, "[]A1");

	// Quoted workbook names are unquoted and unescaped before lookup.
	{
		GnmConventions *convs = gnm_conventions_new ();
		GnmParseError perr;
		GnmExprTop const *texpr;

		convs->input.external_wb = wb_lookup_record;

		last_wb_name = NULL;
		parse_error_init (&perr);
		texpr = gnm_expr_parse_str ("['ab']Sheet1!A1", &f->pp,
					    GNM_EXPR_PARSE_DEFAULT,
					    convs, &perr);
		g_assert_nonnull (texpr);
		g_assert_cmpstr (last_wb_name, ==, "ab");
		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);

		parse_error_init (&perr);
		texpr = gnm_expr_parse_str ("['a\\'b']Sheet1!A1", &f->pp,
					    GNM_EXPR_PARSE_DEFAULT,
					    convs, &perr);
		g_assert_nonnull (texpr);
		g_assert_cmpstr (last_wb_name, ==, "a'b");
		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);

		parse_error_init (&perr);
		texpr = gnm_expr_parse_str ("[Book1]Sheet1!A1", &f->pp,
					    GNM_EXPR_PARSE_DEFAULT,
					    convs, &perr);
		g_assert_nonnull (texpr);
		g_assert_cmpstr (last_wb_name, ==, "Book1");
		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);

		g_free (last_wb_name);
		last_wb_name = NULL;
		g_object_unref (convs);
	}

	fixture_free (f);
}

static void
test_workbook_level_position (void)
{
	ParserFixture *f = fixture_new ();
	GnmParsePos pp;
	GnmParseError perr;
	GnmExprTop const *texpr;
	GnmNamedExpr *wb_name, *local_name;

	wb_name = fixture_add_name (f, NULL, "WbName", "Sheet1!$A$1:$B$2");
	local_name = fixture_add_name (f, f->sheet, "Local", "7");

	// A position that has a workbook but no sheet.
	parse_pos_init (&pp, f->wb, NULL, 0, 0);

	// Sheets are found through the workbook.
	parse_error_init (&perr);
	texpr = gnm_expr_parse_str ("Sheet1!C3", &pp, GNM_EXPR_PARSE_DEFAULT,
				    gnm_conventions_default, &perr);
	g_assert_nonnull (texpr);
	g_assert (gnm_expr_top_get_cellref (texpr)->sheet == f->sheet);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	// So are workbook level names, but sheet level ones are not.
	parse_error_init (&perr);
	texpr = gnm_expr_parse_str ("WbName", &pp, GNM_EXPR_PARSE_DEFAULT,
				    gnm_conventions_default, &perr);
	g_assert_nonnull (texpr);
	g_assert (texpr->expr->name.name == wb_name);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str ("Local", &pp, GNM_EXPR_PARSE_DEFAULT,
				    gnm_conventions_default, &perr);
	g_assert_nonnull (texpr);
	g_assert (texpr->expr->name.name != local_name);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	// Without a sheet, explicit sheet references cannot be forced.
	parse_error_init (&perr);
	texpr = gnm_expr_parse_str
		("A1", &pp, GNM_EXPR_PARSE_FORCE_EXPLICIT_SHEET_REFERENCES,
		 gnm_conventions_default, &perr);
	g_assert_null (texpr);
	g_assert_nonnull (perr.err);
	g_assert_cmpint (perr.err->code, ==, PERR_SHEET_IS_REQUIRED);
	parse_error_free (&perr);

	// ... but an already explicit sheet is fine.
	parse_error_init (&perr);
	texpr = gnm_expr_parse_str
		("Sheet1!A1", &pp, GNM_EXPR_PARSE_FORCE_EXPLICIT_SHEET_REFERENCES,
		 gnm_conventions_default, &perr);
	g_assert_nonnull (texpr);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	fixture_free (f);
}

static void
test_empty_parentheses (void)
{
	ParserFixture *f = fixture_new ();

	parse_fails (f, "()", PERR_INVALID_EMPTY);
	parse_fails (f, "1+()", PERR_INVALID_EMPTY);

	// Function calls, on the other hand, may have no arguments.
	{
		GnmExprTop const *texpr = parse_ok (f, "PI()");
		g_assert_cmpint (texpr->expr->func.argc, ==, 0);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

static void
test_roundtrip_references (void)
{
	static char const *const exprs[] = {
		"Sheet2!A1", "Sheet2!$A$1", "Sheet2!A1:B2", "Sheet2!K:Z",
		"Sheet2!3:5", "'My Sheet'!A1", "'My Sheet'!A1:B2",
		"'It\\'s'!A1", "'2020'!A1", "'A1'!B2", "'R1C1'!B2",
		"Plain!B2",
		"Sheet1:Sheet3!B2", "Sheet1:Sheet3!A1:C4",
		"Sheet1:'My Sheet'!A1", "Sheet1:'My Sheet'!A1:B2",
		"SUM(Sheet2!A1:A3,'My Sheet'!B1)",
		"WbName", "Sheet1!Local", "'My Sheet'!WbName",
		"WbName A1", "Answer+Sheet2!A1"
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	fixture_add_sheets (f);
	fixture_add_name (f, NULL, "WbName", "Sheet1!$A$1:$B$2");
	fixture_add_name (f, f->sheet, "Local", "7");
	fixture_add_name (f, NULL, "Answer", "42");

	for (i = 0; i < G_N_ELEMENTS (exprs); i++) {
		GnmExprTop const *first = parse_ok (f, exprs[i]);
		char *text = gnm_expr_top_as_string (first, &f->pp,
						     gnm_conventions_default);
		GnmExprTop const *second = parse_ok (f, text);
		char *text2;

		if (!gnm_expr_top_equal (first, second))
			g_test_message ("Round-trip changed \"%s\": "
					"printed \"%s\".", exprs[i], text);
		g_assert (gnm_expr_top_equal (first, second));

		text2 = gnm_expr_top_as_string (second, &f->pp,
						gnm_conventions_default);
		g_assert_cmpstr (text, ==, text2);

		g_free (text2);
		gnm_expr_top_unref (second);
		g_free (text);
		gnm_expr_top_unref (first);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Non-default conventions.
// -------------------------------------------------------------------------

// R1C1 references: offsets are relative to the referencing cell, so the
// parse position must not shift them.
static void
test_conventions_r1c1 (void)
{
	GnmConventions const *convs = gnm_conventions_xls_r1c1;
	ParserFixture *f = fixture_new ();
	int last_col = gnm_sheet_get_last_col (f->sheet);
	int last_row = gnm_sheet_get_last_row (f->sheet);
	GnmExprTop const *at_a1, *at_f8;

	fixture_add_sheets (f);
	{
		Sheet *sheet;

		sheet = workbook_sheet_add (f->wb, -1, 128, 128);
		g_object_set (sheet, "name", "Small", NULL);
		sheet = workbook_sheet_add (f->wb, -1, GNM_DEFAULT_COLS, 131072);
		g_object_set (sheet, "name", "Tall", NULL);
	}
	f->pp.eval.col = 5;
	f->pp.eval.row = 7;

	assert_cellref_using (f, "R1C1", convs, 0, 0, FALSE, FALSE);
	assert_cellref_using (f, "r1c1", convs, 0, 0, FALSE, FALSE);
	assert_cellref_using (f, "RC", convs, 0, 0, TRUE, TRUE);
	assert_cellref_using (f, "R[3]C[-2]", convs, -2, 3, TRUE, TRUE);
	assert_cellref_using (f, "R[-2]C", convs, 0, -2, TRUE, TRUE);
	assert_cellref_using (f, "R1C[2]", convs, 2, 0, TRUE, FALSE);
	assert_cellref_using (f, "R[2]C3", convs, 2, 2, FALSE, TRUE);
	assert_cellref_using (f, "Sheet1!R1C1", convs, 0, 0, FALSE, FALSE);
	assert_cellref_using (f, "Sheet1!R[1]C[1]", convs, 1, 1, TRUE, TRUE);

	assert_range_using (f, "R2", convs, 0, 1, last_col, 1, FALSE, FALSE);
	assert_range_using (f, "C3", convs, 2, 0, 2, last_row, FALSE, FALSE);
	assert_range_using (f, "R1:R3", convs, 0, 0, last_col, 2, FALSE, FALSE);
	assert_range_using (f, "C1:C3", convs, 0, 0, 2, last_row, FALSE, FALSE);
	assert_range_using (f, "R1C1:R2C3", convs, 0, 0, 2, 1, FALSE, FALSE);
	assert_range_using (f, "RC:R[2]C[2]", convs, 0, 0, 2, 2, TRUE, TRUE);
	assert_range_using (f, "R[1]C:R[2]C", convs, 0, 1, 0, 2, TRUE, TRUE);
	assert_range_using (f, "Sheet1:Sheet3!R1C1:R2C3",
			    convs, 0, 0, 2, 1, FALSE, FALSE);

	// Endpoints of a 3D range use the end sheet's limits.
	assert_range_using (f, "Sheet1:Small!R2", convs,
			    0, 1, 127, 1, FALSE, FALSE);
	assert_range_using (f, "Sheet1:Tall!R2:R70000", convs,
			    0, 1, last_col, 69999, FALSE, FALSE);

	assert_prints_using (f, "R1C1", "R1C1", convs);
	assert_prints_using (f, "RC", "RC", convs);
	assert_prints_using (f, "R[3]C[-2]", "R[3]C[-2]", convs);
	assert_prints_using (f, "R1C[2]", "R1C[2]", convs);
	assert_prints_using (f, "R2", "R2", convs);
	assert_prints_using (f, "C3", "C3", convs);
	assert_prints_using (f, "R1:R3", "R1:R3", convs);
	assert_prints_using (f, "C1:C3", "C1:C3", convs);
	assert_prints_using (f, "R1C1:R2C3", "R1C1:R2C3", convs);
	assert_prints_using (f, "RC:R[2]C[2]", "RC:R[2]C[2]", convs);
	assert_prints_using (f, "Sheet1!R1C1", "Sheet1!R1C1", convs);
	assert_prints_using (f, "Sheet1:Sheet3!R1C1:R2C3",
			    "Sheet1:Sheet3!R1C1:R2C3", convs);
	assert_prints_using (f, "Sheet1:Small!R2", "Sheet1:Small!R2", convs);
	assert_prints_using (f, "Sheet1:Tall!R2:R70000",
			    "Sheet1:Tall!R2:R70000", convs);

	// A1-style spellings must not silently become references.
	{
		GnmParseError perr;
		GnmExprTop const *texpr;

		parse_error_init (&perr);
		texpr = gnm_expr_parse_str ("A1", &f->pp,
					    GNM_EXPR_PARSE_DEFAULT,
					    convs, &perr);

		if (texpr != NULL) {
			g_assert_null (gnm_expr_top_get_cellref (texpr));
			gnm_expr_top_unref (texpr);
		}
		parse_error_free (&perr);
	}

	// Relative offsets mean the same thing wherever they are parsed.
	f->pp.eval.col = 0;
	f->pp.eval.row = 0;
	at_a1 = parse_ok_using (f, "R[3]C[-2]", convs);
	f->pp.eval.col = 5;
	f->pp.eval.row = 7;
	at_f8 = parse_ok_using (f, "R[3]C[-2]", convs);
	g_assert (gnm_expr_top_equal (at_a1, at_f8));
	gnm_expr_top_unref (at_f8);
	gnm_expr_top_unref (at_a1);

	{
		static char const *const corpus[] = {
			"R1C1", "r1c1", "RC", "R[3]C[-2]", "R[-2]C",
			"R1C[2]", "R[2]C3", "R2", "C3", "R1:R3", "C1:C3",
			"R1C1:R2C3", "RC:R[2]C[2]", "R[1]C:R[2]C",
			"R:R", "C:C", "SUM(R[1]C[1])"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (corpus); i++)
			assert_roundtrip_using (f, corpus[i], convs);
	}

	// Excel's '^' is left associative, as in OpenFormula.
	assert_shape_using (f, "2^3^2", "(^ (paren (^ 2 3)) 2)", convs);
	assert_prints_using (f, "2^3^2", "(2^3)^2", convs);

	// A sheet switched to R1C1 conventions supplies them to the parser
	// when none are passed in.
	g_object_set (f->sheet, "use-r1c1", TRUE, NULL);
	{
		gboolean use_r1c1;
		GnmParseError perr;
		GnmExprTop const *texpr;
		GnmCellRef const *ref;

		g_object_get (f->sheet, "use-r1c1", &use_r1c1, NULL);
		g_assert (use_r1c1);

		parse_error_init (&perr);
		texpr = gnm_expr_parse_str ("R[3]C[-2]", &f->pp,
					    GNM_EXPR_PARSE_DEFAULT, NULL, &perr);
		if (texpr == NULL)
			g_test_message ("Failed to parse \"R[3]C[-2]\": %s",
					(perr.err != NULL
					 && perr.err->message != NULL)
					? perr.err->message
					: "(no error message)");
		g_assert_nonnull (texpr);
		ref = gnm_expr_top_get_cellref (texpr);
		g_assert_nonnull (ref);
		g_assert_cmpint (ref->col, ==, -2);
		g_assert_cmpint (ref->row, ==, 3);
		g_assert (ref->col_relative && ref->row_relative);
		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);

		// Repeat ranges must use the sheet's conventions too.
		{
			GnmRange r;

			g_assert (print_load_repeat_range ("C1:C3", &r,
							   f->sheet));
			g_assert_cmpint (r.start.col, ==, 0);
			g_assert_cmpint (r.end.col, ==, 2);
			g_assert_cmpint (r.start.row, ==, 0);
			g_assert_cmpint (r.end.row, ==,
					 gnm_sheet_get_last_row (f->sheet));

			g_assert (print_load_repeat_range ("R1C1:R3C1", &r,
							   f->sheet));
			g_assert_cmpint (r.start.col, ==, 0);
			g_assert_cmpint (r.end.col, ==, 0);
			g_assert_cmpint (r.start.row, ==, 0);
			g_assert_cmpint (r.end.row, ==, 2);
		}

		g_object_set (f->sheet, "use-r1c1", FALSE, NULL);
	}

	fixture_free (f);
}

// The XML I/O conventions write full-column and full-row references in
// the older explicit-range form, which must still mean the same range.
static void
test_conventions_xml_io (void)
{
	GnmConventions *convs = gnm_xml_io_conventions ();
	ParserFixture *f = fixture_new ();
	int last_col = gnm_sheet_get_last_col (f->sheet);
	int last_row = gnm_sheet_get_last_row (f->sheet);

	fixture_add_sheets (f);

	{
		static char const *const identity[] = {
			"A1", "A1:B2", "$A$1:$B$2", "$C42", "$C$42",
			"Sheet1!A1:B2", "Sheet1:Sheet3!A1:B2"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (identity); i++)
			assert_prints_using (f, identity[i], identity[i],
					     convs);
	}

	// Whole-column/row references become explicit ranges.
	assert_prints_using (f, "K:Z", "K$1:Z$65536", convs);
	assert_prints_using (f, "$K:$Z", "$K$1:$Z$65536", convs);
	assert_prints_using (f, "K:K", "K$1:K$65536", convs);
	assert_prints_using (f, "3:5", "$A3:$IV5", convs);
	assert_prints_using (f, "$3:$5", "$A$3:$IV$5", convs);
	assert_prints_using (f, "1:65536", "$A1:$IV65536", convs);
	assert_prints_using (f, "$K:Z", "$K$1:Z$65536", convs);
	assert_prints_using (f, "K:$Z", "K$1:$Z$65536", convs);
	assert_prints_using (f, "Sheet1!K:Z", "Sheet1!K$1:Z$65536", convs);
	assert_prints_using (f, "Sheet1:Sheet3!K:Z",
			    "Sheet1:Sheet3!K$1:Z$65536", convs);

	// The remapped text parses back to the same coordinates.
	assert_range_using (f, "K$1:Z$65536", convs,
			    10, 0, 25, last_row, TRUE, FALSE);
	assert_range_using (f, "$A3:$IV5", convs,
			    0, 2, last_col, 4, FALSE, TRUE);

	// Round-trips are stable, at the origin and at an offset.
	{
		static char const *const corpus[] = {
			"A1", "A1:B2", "$A$1:$B$2", "$C42", "K:Z", "$K:$Z",
			"K:K", "3:5", "$3:$5", "1:65536", "$K:Z", "K:$Z",
			"Sheet1!K:Z", "Sheet1:Sheet3!K:Z", "SUM(A1:B2,3)"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (corpus); i++)
			assert_roundtrip_using (f, corpus[i], convs);

		f->pp.eval.col = 5;
		f->pp.eval.row = 7;
		for (i = 0; i < G_N_ELEMENTS (corpus); i++)
			assert_roundtrip_using (f, corpus[i], convs);
	}

	g_object_unref (convs);
	fixture_free (f);
}

// The flags used by the OpenOffice.org import filter, with the standard
// parsers in place of the filter's ODF-specific handlers.
static GnmConventions *
openoffice_conventions_new (void)
{
	GnmConventions *convs = gnm_conventions_new ();

	convs->decode_ampersands = TRUE;
	convs->exp_is_left_associative = TRUE;
	convs->intersection_char = '!';
	convs->union_char = '~';
	convs->decimal_sep_dot = TRUE;
	convs->range_sep_colon = TRUE;
	convs->arg_sep = ';';
	convs->array_col_sep = ';';
	convs->array_row_sep = '|';

	return convs;
}

static void
test_conventions_openoffice (void)
{
	GnmConventions *convs = openoffice_conventions_new ();
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;

	// Arguments are separated by ';', arrays by ';' and '|'.
	texpr = parse_ok_using (f, "SUM(1;2;3)", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "{1;2|3;4}", convs);
	g_assert_cmpint (array_width (f, gnm_expr_top_get_constant (texpr)),
			 ==, 2);
	g_assert_cmpint (array_height (f, gnm_expr_top_get_constant (texpr)),
			 ==, 2);
	gnm_expr_top_unref (texpr);

	parse_must_fail_using (f, "{1,2;3,4}", convs);

	// '~' is the union operator; a parenthesized union makes a set.
	texpr = parse_ok_using (f, "(A1~B2)", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	// '!' is the intersection operator.
	texpr = parse_ok_using (f, "A1:B2!B2:C3", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_INTERSECT);
	gnm_expr_top_unref (texpr);

	// ... which must not stop error literals from parsing.
	texpr = parse_ok_using (f, "#DIV/0!", convs);
	g_assert_cmpint (value_error_classify (gnm_expr_top_get_constant (texpr)),
			 ==, GNM_ERROR_DIV0);
	gnm_expr_top_unref (texpr);

	// Ampersand escapes.
	texpr = parse_ok_using (f, "&quot;a&quot;&quot;b&quot;", convs);
	{
		GnmValue const *v = gnm_expr_top_get_constant (texpr);

		g_assert_cmpint (v->v_any.type, ==, VALUE_STRING);
		g_assert_cmpstr (value_peek_string (v), ==, "a\"b");
	}
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "1&amp;2", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CAT);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "1&lt;&gt;2", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NOT_EQUAL);
	gnm_expr_top_unref (texpr);

	// The exponent operator is left associative.
	assert_shape_using (f, "2^3^2", "(^ (paren (^ 2 3)) 2)", convs);

	// Printing follows the same separators and operators.
	assert_prints_using (f, "SUM(1;2;3)", "sum(1;2;3)", convs);
	assert_prints_using (f, "{1;2|3;4}", "{1;2|3;4}", convs);
	assert_prints_using (f, "(A1~B2)", "(A1;B2)", convs);
	// A union is one argument, not several.
	assert_prints_using (f, "SUM(A1~B2)", "sum((A1;B2))", convs);
	assert_prints_using (f, "LARGE(A1~B2~C3;1)", "large((A1;B2;C3);1)", convs);
	assert_prints_using (f, "A1:B2!B2:C3", "A1:B2!B2:C3", convs);
	assert_prints_using (f, "#DIV/0!", "#DIV/0!", convs);
	assert_prints_using (f, "&quot;abc&quot;", "\"abc\"", convs);
	assert_prints_using (f, "1&amp;2", "1&2", convs);
	assert_prints_using (f, "1&lt;2", "1<2", convs);
	assert_prints_using (f, "1&lt;&gt;2", "1<>2", convs);
	assert_prints_using (f, "2^3^2", "(2^3)^2", convs);

	{
		static char const *const corpus[] = {
			"SUM(1;2;3)", "{1;2|3;4}", "(A1~B2)", "SUM(A1~B2)",
			"A1:B2!B2:C3", "#DIV/0!", "#NAME?", "&quot;abc&quot;",
			"&quot;a&quot;&quot;b&quot;", "1&amp;2", "1&lt;2",
			"1&lt;&gt;2", "2^3^2", "-2^2", "$A$1", "TRUE()"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (corpus); i++)
			assert_roundtrip_using (f, corpus[i], convs);
	}

	g_object_unref (convs);
	fixture_free (f);
}

// The flags used by the Excel xlsx import/export filter, with the
// standard parsers; the filter adds handlers for Excel strings, _xlfn.
// function names, and external references.
static GnmConventions *
xlsx_conventions_mimic_new (void)
{
	GnmConventions *convs = gnm_conventions_new ();

	convs->decimal_sep_dot = TRUE;
	convs->exp_is_left_associative = TRUE;
	convs->range_sep_colon = TRUE;
	convs->sheet_name_sep = '!';
	convs->arg_sep = ',';
	convs->array_col_sep = ',';
	convs->array_row_sep = ';';
	convs->output.translated = FALSE;

	return convs;
}

static void
test_conventions_xlsx (void)
{
	GnmConventions *convs = xlsx_conventions_mimic_new ();
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;

	fixture_add_sheets (f);

	// Commas separate arguments and array columns; ';' array rows.
	texpr = parse_ok_using (f, "SUM(1,2,3)", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "{1,2;3,4}", convs);
	g_assert_cmpint (array_width (f, gnm_expr_top_get_constant (texpr)),
			 ==, 2);
	g_assert_cmpint (array_height (f, gnm_expr_top_get_constant (texpr)),
			 ==, 2);
	gnm_expr_top_unref (texpr);

	// Space is intersection; a parenthesized comma list is a union.
	texpr = parse_ok_using (f, "A1:B2 C2:D3", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_INTERSECT);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "(A1,B2)", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	// Error literals carry their Excel spelling.
	texpr = parse_ok_using (f, "#DIV/0!", convs);
	g_assert_cmpint (value_error_classify (gnm_expr_top_get_constant (texpr)),
			 ==, GNM_ERROR_DIV0);
	gnm_expr_top_unref (texpr);

	// Whole-column and whole-row references work as function arguments.
	texpr = parse_ok_using (f, "SUM(E:E)", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	{
		GnmValue const *v =
			gnm_expr_get_constant (texpr->expr->func.argv[0]);

		g_assert_nonnull (v);
		g_assert_cmpint (v->v_any.type, ==, VALUE_CELLRANGE);
	}
	gnm_expr_top_unref (texpr);

	// Excel escapes a quote in a sheet name by doubling it.
	texpr = parse_ok_using (f, "'It''s'!A1", convs);
	{
		GnmCellRef const *ref = gnm_expr_top_get_cellref (texpr);

		g_assert_nonnull (ref);
		g_assert (ref->sheet == sheet_named (f, "It's"));
	}
	gnm_expr_top_unref (texpr);

	// Excel's exponentiation is left associative.
	assert_shape_using (f, "2^3^2", "(^ (paren (^ 2 3)) 2)", convs);

	// Printing uses the same separators.
	assert_prints_using (f, "SUM(1,2,3)", "sum(1,2,3)", convs);
	assert_prints_using (f, "{1,2;3,4}", "{1,2;3,4}", convs);
	assert_prints_using (f, "A1:B2 C2:D3", "A1:B2 C2:D3", convs);
	assert_prints_using (f, "(A1,B2)", "(A1,B2)", convs);
	assert_prints_using (f, "#DIV/0!", "#DIV/0!", convs);
	assert_prints_using (f, "Sheet1!A1", "Sheet1!A1", convs);
	assert_prints_using (f, "2^3^2", "(2^3)^2", convs);

	{
		static char const *const corpus[] = {
			"SUM(1,2,3)", "{1,2;3,4}", "A1:B2 C2:D3", "(A1,B2)",
			"#DIV/0!", "#N/A", "Sheet1!A1", "Sheet1:Sheet3!A1:B2",
			"SUM(E:E)", "SUM(5:5)",
			"2^3^2", "2^-2", "$A$1", "50%", "1<2", "\"a\"&\"b\""
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (corpus); i++)
			assert_roundtrip_using (f, corpus[i], convs);
	}

	g_object_unref (convs);
	fixture_free (f);
}

// The conventions the old Applix reader used: hash logicals, "A1..B2"
// ranges, and absolute sheet references.
static void
test_legacy_conventions (void)
{
	GnmConventions *convs = gnm_conventions_new ();
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;

	convs->accept_hash_logicals = TRUE;
	convs->range_sep_dotdot = TRUE;
	convs->allow_absolute_sheet_references = TRUE;

	// "#NOT#", "#AND#" and "#OR#" are function calls.
	texpr = parse_ok_using (f, "#NOT#1", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert (texpr->expr->func.func == gnm_func_lookup ("NOT", NULL));
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "1#AND#2", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert (texpr->expr->func.func == gnm_func_lookup ("AND", NULL));
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok_using (f, "1#OR#2", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert (texpr->expr->func.func == gnm_func_lookup ("OR", NULL));
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	parse_must_fail (f, "#NOT#1");

	// "A1..B2" is the range A1:B2 in this dialect.
	assert_range_using (f, "A1..B2", convs, 0, 0, 1, 1, TRUE, TRUE);
	parse_must_fail (f, "A1..B2");

	// An absolute sheet reference is written "$Sheet1".
	fixture_add_name (f, f->sheet, "myname", "1+2");
	texpr = parse_ok_using (f, "'$Sheet1'!myname", convs);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);
	gnm_expr_top_unref (texpr);
	parse_fails (f, "'$Sheet1'!myname", PERR_UNKNOWN_SHEET);

	g_object_unref (convs);
	fixture_free (f);
}

// On sheets wide enough, text that looks like a cell reference can be
// one; a following "(" must still make it a function call.
static void
test_wide_sheets (void)
{
	ParserFixture *f = fixture_new ();
	GOUndo *undo;
	gboolean err = FALSE;
	GnmExprTop const *texpr;

	// "ABC1" is beyond a normal sheet's 256 columns.
	parse_fails (f, "ABC1", PERR_UNKNOWN_NAME);

	undo = gnm_sheet_resize (f->sheet, 16384, 65536, NULL, &err);
	g_assert (!err);
	g_clear_object (&undo);

	assert_cellref_using (f, "ABC1", gnm_conventions_default,
			      730, 0, TRUE, TRUE);

	texpr = parse_ok (f, "ABC1(2)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	g_assert_null (gnm_expr_top_get_cellref (texpr));
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

// The far end of a 3D reference is limited by the end sheet, not by the
// start sheet.
static void
test_3d_reference_limits (void)
{
	ParserFixture *f = fixture_new ();
	Sheet *small = workbook_sheet_add (f->wb, -1, 128, 128);

	g_object_set (small, "name", "Small", NULL);

	assert_range (f, "Sheet1:Small!C:D", 2, 0, 3, 127, TRUE, FALSE);
	parse_must_fail_using (f, "Sheet1:Small!B:IV",
			       gnm_conventions_default);
	parse_must_fail_using (f, "Sheet1:Small!2:200",
			       gnm_conventions_default);

	fixture_free (f);
}

static void
register_parser_tests (void)
{
	g_test_add_func ("/parser/conventions-r1c1", test_conventions_r1c1);
	g_test_add_func ("/parser/conventions-xml-io", test_conventions_xml_io);
	g_test_add_func ("/parser/conventions-openoffice",
			 test_conventions_openoffice);
	g_test_add_func ("/parser/conventions-xlsx", test_conventions_xlsx);
	g_test_add_func ("/parser/legacy-conventions", test_legacy_conventions);
	g_test_add_func ("/parser/wide-sheets", test_wide_sheets);
	g_test_add_func ("/parser/3d-reference-limits",
			 test_3d_reference_limits);
	g_test_add_func ("/parser/constants", test_constants);
	g_test_add_func ("/parser/evaluation", test_evaluation);
	g_test_add_func ("/parser/cellrefs", test_cellrefs);
	g_test_add_func ("/parser/column-overflow", test_column_overflow);
	g_test_add_func ("/parser/range-refs", test_range_refs);
	g_test_add_func ("/parser/errors", test_errors);
	g_test_add_func ("/parser/c-isms", test_c_isms);
	g_test_add_func ("/parser/unknown-name-flags", test_unknown_name_flags);
	g_test_add_func ("/parser/parse-flags", test_parse_flags);
	g_test_add_func ("/parser/roundtrip", test_roundtrip);
	g_test_add_func ("/parser/function-calls", test_function_calls);
	g_test_add_func ("/parser/strings", test_strings);
	g_test_add_func ("/parser/error-literals", test_error_literals);
	g_test_add_func ("/parser/binary-precedence", test_binary_precedence);
	g_test_add_func ("/parser/unary-precedence", test_unary_precedence);
	g_test_add_func ("/parser/intersection-and-space",
			 test_intersection_and_space);
	g_test_add_func ("/parser/range-ctor-and-sets",
			 test_range_ctor_and_sets);
	g_test_add_func ("/parser/unicode-operators", test_unicode_operators);
	g_test_add_func ("/parser/invalid-operators", test_invalid_operators);
	g_test_add_func ("/parser/roundtrip-operators",
			 test_roundtrip_operators);
	g_test_add_func ("/parser/array-dimensions", test_array_dimensions);
	g_test_add_func ("/parser/array-elements", test_array_elements);
	g_test_add_func ("/parser/invalid-arrays", test_invalid_arrays);
	g_test_add_func ("/parser/arrays-in-expressions",
			 test_arrays_in_expressions);
	g_test_add_func ("/parser/roundtrip-arrays", test_roundtrip_arrays);
	g_test_add_func ("/parser/sheet-names", test_sheet_names);
	g_test_add_func ("/parser/invalid-sheet-refs", test_invalid_sheet_refs);
	g_test_add_func ("/parser/sheet-ref-printing", test_sheet_ref_printing);
	g_test_add_func ("/parser/3d-references", test_3d_references);
	g_test_add_func ("/parser/defined-names", test_defined_names);
	g_test_add_func ("/parser/shadowed-names", test_shadowed_names);
	g_test_add_func ("/parser/names-in-expressions",
			 test_names_in_expressions);
	g_test_add_func ("/parser/name-spelling", test_name_spelling);
	g_test_add_func ("/parser/workbook-prefix", test_workbook_prefix);
	g_test_add_func ("/parser/workbook-level-position",
			 test_workbook_level_position);
	g_test_add_func ("/parser/empty-parentheses", test_empty_parentheses);
	g_test_add_func ("/parser/roundtrip-references",
			 test_roundtrip_references);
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

	register_parser_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
