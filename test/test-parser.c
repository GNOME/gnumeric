/*
 * test-parser.c: Tests for the Gnumeric expression parser.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /parser/.
 * They are run by test/t2100-parser.pl.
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
#include <gnm-format.h>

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
		g_assert (texpr != NULL);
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
	g_assert (texpr == NULL);

	g_assert (perr.err != NULL);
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
	g_assert (texpr == NULL);
	g_assert (perr.err != NULL);

	parse_error_free (&perr);
}

static void
parse_must_fail (ParserFixture *f, char const *text)
{
	parse_must_fail_with_flags (f, text, GNM_EXPR_PARSE_DEFAULT);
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
	g_assert (texpr != NULL);
	return GNM_EXPR_GET_OPER (texpr->expr);
}

static void
assert_eval_number (ParserFixture *f, char const *text, gnm_float expected)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue *value = eval (f, texpr);

	g_assert (value != NULL);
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

	g_assert (value != NULL);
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

	g_assert (value != NULL);
	g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (value), ==, expected);

	value_release (value);
	gnm_expr_top_unref (texpr);
}

/* ------------------------------------------------------------------------- */
/* Constants								     */
/* ------------------------------------------------------------------------- */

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

	/* Exponents must work with an uppercase E and no explicit sign.  */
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

/* ------------------------------------------------------------------------- */
/* Precedence and associativity, checked on the expression tree.	     */
/* ------------------------------------------------------------------------- */

static void
test_precedence (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmExpr const *expr;

	/* Multiplication must bind tighter than addition.  */
	texpr = parse_ok (f, "1+2*3");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_ADD);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a),
			 ==, GNM_EXPR_OP_CONSTANT);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b),
			 ==, GNM_EXPR_OP_MULT);
	gnm_expr_top_unref (texpr);

	/* Explicit parentheses must be preserved in the tree.  */
	texpr = parse_ok (f, "(1+2)*3");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_MULT);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a),
			 ==, GNM_EXPR_OP_PAREN);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a->unary.value),
			 ==, GNM_EXPR_OP_ADD);
	gnm_expr_top_unref (texpr);

	/* Subtraction is left associative.  */
	texpr = parse_ok (f, "1-2-3");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_SUB);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a),
			 ==, GNM_EXPR_OP_SUB);
	gnm_expr_top_unref (texpr);

	/* Addition and subtraction share a precedence level.  */
	texpr = parse_ok (f, "1+2-3");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_SUB);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a),
			 ==, GNM_EXPR_OP_ADD);
	gnm_expr_top_unref (texpr);

	/* Exponentiation is right associative: 2^3^2 is 2^(3^2).  */
	texpr = parse_ok (f, "2^3^2");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_EXP);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b),
			 ==, GNM_EXPR_OP_PAREN);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b->unary.value),
			 ==, GNM_EXPR_OP_EXP);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Unary minus versus exponentiation.					     */
/* ------------------------------------------------------------------------- */

static void
test_unary_exponent (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmExpr const *expr;
	GnmValue *value;
	char *text;

	/* Gnumeric deliberately lets unary minus bind tighter than
	 * exponentiation: -2^2 means (-2)^2, not -(2^2).  */
	texpr = parse_ok (f, "-2^2");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_EXP);
	/* The unary minus is folded into the constant, and the parser stores
	 * the disambiguating parentheses in the tree.  */
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a),
			 ==, GNM_EXPR_OP_PAREN);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a->unary.value),
			 ==, GNM_EXPR_OP_CONSTANT);
	g_assert_cmpfloat_with_epsilon
		(value_get_as_float (gnm_expr_get_constant
				     (expr->binary.value_a->unary.value)),
		 -2, 1e-9);

	value = eval (f, texpr);
	g_assert (value != NULL);
	g_assert_cmpint (value->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat_with_epsilon (value_get_as_float (value), 4, 1e-9);
	value_release (value);

	/* Re-rendering must make the interpretation explicit, otherwise the
	 * text would suggest the normal mathematical reading -(2^2).  */
	text = gnm_expr_top_as_string (texpr, &f->pp, gnm_conventions_default);
	g_assert_cmpstr (text, ==, "(-2)^2");
	g_free (text);

	/* The parenthesized form parses back to the same expression.  */
	{
		GnmExprTop const *again = parse_ok (f, "(-2)^2");
		g_assert (gnm_expr_top_equal (texpr, again));
		gnm_expr_top_unref (again);
	}
	gnm_expr_top_unref (texpr);

	/* The other bracketing really does mean something else.  */
	assert_eval_number (f, "-(2^2)", -4);

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Evaluation results: these catch precedence/associativity mistakes	     */
/* without depending on how the parser prints the expression back.	     */
/* ------------------------------------------------------------------------- */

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

/* ------------------------------------------------------------------------- */
/* Cell and range references						     */
/* ------------------------------------------------------------------------- */

static char *
cell_label (int col, int row)
{
	return g_strdup_printf ("%s%d", col_name (col), row + 1);
}

static void
assert_range (ParserFixture *f, char const *text,
	      int a_col, int a_row, int b_col, int b_row,
	      gboolean col_relative, gboolean row_relative)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GnmValue *range = gnm_expr_top_get_range (texpr);
	GnmRangeRef const *rr;

	g_assert (range != NULL);
	g_assert_cmpint (range->v_any.type, ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, a_col);
	g_assert_cmpint (rr->a.row, ==, a_row);
	g_assert_cmpint (rr->b.col, ==, b_col);
	g_assert_cmpint (rr->b.row, ==, b_row);
	/* A whole-column range has relative columns and fixed rows; a
	 * whole-row range is the other way around.  */
	g_assert_cmpint (rr->a.col_relative, ==, col_relative);
	g_assert_cmpint (rr->a.row_relative, ==, row_relative);
	g_assert_cmpint (rr->b.col_relative, ==, col_relative);
	g_assert_cmpint (rr->b.row_relative, ==, row_relative);

	value_release (range);
	gnm_expr_top_unref (texpr);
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
	g_assert (ref != NULL);
	g_assert_cmpint (ref->col, ==, 0);
	g_assert_cmpint (ref->row, ==, 0);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "$B$2");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert_cmpint (ref->col, ==, 1);
	g_assert_cmpint (ref->row, ==, 1);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "$A1");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (!ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "A$1");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "Sheet1!C3");
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (ref->sheet == f->sheet);
	g_assert_cmpint (ref->col, ==, 2);
	g_assert_cmpint (ref->row, ==, 2);
	gnm_expr_top_unref (texpr);

	/* A range reference must be reported as a cellrange value.  */
	texpr = parse_ok (f, "A1:B2");
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	g_assert_cmpint (range->v_any.type, ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert_cmpint (rr->b.row, ==, 1);
	value_release (range);
	gnm_expr_top_unref (texpr);

	/* The last cell of the sheet is valid.  */
	label = cell_label (last_col, last_row);
	texpr = parse_ok (f, label);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert_cmpint (ref->col, ==, last_col);
	g_assert_cmpint (ref->row, ==, last_row);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);
	g_free (label);

	/* ... and so is the fully absolute spelling.  */
	label = g_strdup_printf ("$%s$%d", col_name (last_col), last_row + 1);
	texpr = parse_ok (f, label);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert_cmpint (ref->col, ==, last_col);
	g_assert_cmpint (ref->row, ==, last_row);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);
	g_free (label);

	/* One column or row beyond the sheet must be rejected.  */
	label = cell_label (last_col + 1, 0);
	parse_fails (f, label, PERR_UNKNOWN_NAME);
	g_free (label);

	label = cell_label (last_col, last_row + 1);
	parse_fails (f, label, PERR_UNKNOWN_NAME);
	g_free (label);

	parse_fails (f, "A0", PERR_UNKNOWN_NAME);

	/* A range covering the entire sheet is valid.  */
	first_col = g_strdup (col_name (0));
	last_col_name = g_strdup (col_name (last_col));
	range_text = g_strdup_printf ("%s1:%s%d", first_col, last_col_name,
				      last_row + 1);
	texpr = parse_ok (f, range_text);
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, last_col);
	g_assert_cmpint (rr->b.row, ==, last_row);
	value_release (range);
	gnm_expr_top_unref (texpr);
	g_free (range_text);

	/* A range reaching beyond the sheet is not valid.  */
	range_text = g_strdup_printf ("%s1:%s1", first_col,
				      col_name (last_col + 1));
	parse_fails (f, range_text, PERR_INVALID_EXPRESSION);
	g_free (range_text);

	g_free (last_col_name);
	g_free (first_col);

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Whole-column and whole-row range references.			     */
/* ------------------------------------------------------------------------- */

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

	/* Whole-column ranges: relative columns, fixed rows.  */
	assert_range (f, "K:Z", 10, 0, 25, last_row, TRUE, FALSE);
	assert_range (f, "K:K", 10, 0, 10, last_row, TRUE, FALSE);
	assert_range (f, "Z:Z", 25, 0, 25, last_row, TRUE, FALSE);

	text = g_strdup_printf ("%s:%s", first_name, last_name);
	assert_range (f, text, 0, 0, last_col, last_row, TRUE, FALSE);
	g_free (text);
	text = g_strdup_printf ("%s:%s", last_name, last_name);
	assert_range (f, text, last_col, 0, last_col, last_row, TRUE, FALSE);
	g_free (text);

	/* Absolute column references stay absolute.  */
	texpr = parse_ok (f, "$K:$Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	rr = value_get_rangeref (range);
	g_assert_cmpint (rr->a.col, ==, 10);
	g_assert_cmpint (rr->b.col, ==, 25);
	g_assert (!rr->a.col_relative);
	g_assert (!rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	/* Mixed absolute/relative columns keep each endpoint's own flag.  */
	texpr = parse_ok (f, "$K:Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	rr = value_get_rangeref (range);
	g_assert (!rr->a.col_relative);
	g_assert (rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "K:$Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	rr = value_get_rangeref (range);
	g_assert (rr->a.col_relative);
	g_assert (!rr->b.col_relative);
	value_release (range);
	gnm_expr_top_unref (texpr);

	/* A sheet-qualified whole-column range.  */
	texpr = parse_ok (f, "Sheet1!K:Z");
	range = gnm_expr_top_get_range (texpr);
	g_assert (range != NULL);
	rr = value_get_rangeref (range);
	g_assert (rr->a.sheet == f->sheet);
	g_assert_cmpint (rr->a.col, ==, 10);
	g_assert_cmpint (rr->b.col, ==, 25);
	value_release (range);
	gnm_expr_top_unref (texpr);

	/* Whole-row ranges: fixed columns, relative rows.  */
	text = g_strdup_printf ("1:%d", last_row + 1);
	assert_range (f, text, 0, 0, last_col, last_row, FALSE, TRUE);
	g_free (text);
	assert_range (f, "3:5", 0, 2, last_col, 4, FALSE, TRUE);

	/* Ranges reaching beyond the sheet must be rejected.  */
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

/* ------------------------------------------------------------------------- */
/* Error reporting							     */
/* ------------------------------------------------------------------------- */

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

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* C-isms that must not be accepted as spreadsheet syntax.		     */
/* ------------------------------------------------------------------------- */

static void
test_c_isms (void)
{
	/* C floating-point spellings, with and without unary signs.  These
	 * are identifiers, so they are only rejected when unknown names are
	 * not allowed to become placeholders.  */
	static char const *const bad_names[] = {
		"NaN", "nan", "NAN",
		"Inf", "inf", "INF",
		"Infinity", "infinity", "INFINITY",
		"+NaN", "-NaN", "+Inf", "-Inf",
		"+Infinity", "-Infinity"
	};
	/* C numeric literal spellings.  These must be rejected regardless of
	 * how unknown names are treated.  */
	static char const *const bad_literals[] = {
		/* C numeric prefixes.  */
		"0x123", "0X1F", "0xff", "0x1p3",
		"0b101", "0B101",
		"0o755", "0O755",

		/* C integer and floating-point suffixes.  */
		"1u", "1U", "1l", "1L",
		"1ul", "1UL", "1ull", "1ULL",
		"1.0f", "1.0F", "1.0l", "1.0L",

		/* C digit separators and incomplete exponents.  */
		"1_000",
		"1e", "1e+", "1.0e",

		/* Windows/other-language "d" exponents instead of "e".  */
		"1.0d+20", "1.0D+20", "1.0d-5", "1.0d20", "1d20", "1.0d",

		/* MSVC printf-style spellings.  */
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

/* ------------------------------------------------------------------------- */
/* Unknown-name handling flags						     */
/* ------------------------------------------------------------------------- */

static void
test_unknown_name_flags (void)
{
	static char const *const names[] = { "NaN", "Inf", "Infinity" };
	ParserFixture *f = fixture_new ();
	GnmParseError perr;
	unsigned i;

	/* With UNKNOWN_NAMES_ARE_STRINGS the spellings become plain strings,
	 * never numbers.  */
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		GnmExprTop const *texpr = parse_with_flags
			(f, names[i], GNM_EXPR_PARSE_UNKNOWN_NAMES_ARE_STRINGS,
			 &perr);
		GnmValue const *value;

		g_assert (texpr != NULL);
		value = gnm_expr_top_get_constant (texpr);
		g_assert (value != NULL);
		g_assert_cmpint (value->v_any.type, ==, VALUE_STRING);
		g_assert_cmpstr (value_peek_string (value), ==, names[i]);

		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);
	}

	/* With UNKNOWN_NAMES_ARE_INVALID they must be rejected.  */
	for (i = 0; i < G_N_ELEMENTS (names); i++)
		parse_must_fail_with_flags (f, names[i],
					    GNM_EXPR_PARSE_UNKNOWN_NAMES_ARE_INVALID);

	/* With neither flag they are just unknown names; still not numbers. */
	for (i = 0; i < G_N_ELEMENTS (names); i++) {
		GnmExprTop const *texpr = parse_with_flags
			(f, names[i], GNM_EXPR_PARSE_DEFAULT, &perr);

		g_assert (texpr != NULL);
		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_NAME);

		gnm_expr_top_unref (texpr);
		parse_error_free (&perr);
	}

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Parse flags								     */
/* ------------------------------------------------------------------------- */

static void
test_parse_flags (void)
{
	ParserFixture *f = fixture_new ();
	GnmParseError perr;
	GnmExprTop const *texpr;
	GnmCellRef const *ref;

	texpr = parse_with_flags (f, "A1",
				  GNM_EXPR_PARSE_FORCE_ABSOLUTE_REFERENCES,
				  &perr);
	g_assert (texpr != NULL);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	texpr = parse_with_flags (f, "$A$1",
				  GNM_EXPR_PARSE_FORCE_RELATIVE_REFERENCES,
				  &perr);
	g_assert (texpr != NULL);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	texpr = parse_with_flags (f, "A1",
				  GNM_EXPR_PARSE_FORCE_EXPLICIT_SHEET_REFERENCES,
				  &perr);
	g_assert (texpr != NULL);
	ref = gnm_expr_top_get_cellref (texpr);
	g_assert (ref != NULL);
	g_assert (ref->sheet == f->sheet);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	/* Without the flag multiple expressions are an error; with it they
	 * become a set expression.  */
	texpr = parse_with_flags (f, "1,2",
				  GNM_EXPR_PARSE_PERMIT_MULTIPLE_EXPRESSIONS,
				  &perr);
	g_assert (texpr != NULL);
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);
	parse_error_free (&perr);

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Round-trip property: parse -> print -> parse must be stable and equal.    */
/* ------------------------------------------------------------------------- */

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

		g_assert (text != NULL);
		second = parse_ok (f, text);
		g_assert (second != NULL);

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

/* ------------------------------------------------------------------------- */
/* Function calls and string literals (chunk 1)				     */
/* ------------------------------------------------------------------------- */

static void
test_function_calls (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;

	/* Function names are case insensitive.  */
	assert_eval_number (f, "sum(1,2,3)", 6);
	assert_eval_number (f, "Sum(1,2,3)", 6);

	/* Whitespace is allowed after an opening parenthesis, after an
	 * argument separator, before a closing parenthesis, around binary
	 * operators, and at the end of the text.  (Space is the range
\t * intersection operator, so it is not generally ignorable: leading
\t * space and space before a separator are deliberately not tested.)  */
	assert_eval_number (f, "SUM( 1, 2, 3 ) ", 6);
	assert_eval_number (f, "1 + 2 * 3 ", 7);
	assert_eval_number (f, "( 1 + 2 ) * 3", 9);

	/* Nested calls.  */
	assert_eval_number (f, "SUM(1,SUM(2,3),MAX(4,5))", 11);
	assert_eval_number (f, "ABS(-3)", 3);
	assert_eval_number (f, "ABS(-3)+ABS(4)", 7);

	/* The tree for a function call has the right shape.  */
	texpr = parse_ok (f, "SUM(1,2,3)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "PI()");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 0);
	gnm_expr_top_unref (texpr);

	/* Unknown functions parse (as placeholders) but evaluate to #NAME?.  */
	texpr = parse_ok (f, "NO_SUCH_FUNCTION(1)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	gnm_expr_top_unref (texpr);

	/* Malformed calls.  */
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

	/* In the native syntax a backslash escapes the next character.  */
	assert_eval_string (f, "\"a\\\"b\"", "a\"b");
	assert_eval_string (f, "\"\\\"\"", "\"");
	assert_eval_string (f, "\"a\\\\b\"", "a\\b");
	assert_eval_string (f, "\"\\\\\"", "\\");

	/* A doubled quote is the Excel/ODF convention and is not an escape
	 * here: it ends the string and starts another, which is not valid.  */
	parse_must_fail (f, "\"a\"\"b\"");
	parse_must_fail (f, "\"\"\"\"");

	/* Operators and brackets inside strings are not operators.  */
	assert_eval_string (f, "\"1+2\"", "1+2");
	assert_eval_string (f, "\"(\"", "(");
	assert_eval_string (f, "\"A1:B2\"", "A1:B2");
	assert_eval_string (f, "\"a,b\"", "a,b");
	assert_eval_string (f, "\" padded \"", " padded ");

	/* Concatenation chains.  */
	assert_eval_string (f, "\"a\"&\"b\"&\"c\"", "abc");
	assert_eval_string (f, "\"x\"&1", "x1");

	/* Printing re-escapes quotes and backslashes so that the text parses
	 * back to the same string.  */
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

	/* Non-ASCII text survives.  */
	assert_eval_string (f, "\"\xc3\xa6\xc3\xb8\xc3\xa5\"", "\xc3\xa6\xc3\xb8\xc3\xa5");

	/* Unterminated strings.  */
	parse_fails (f, "\"abc", PERR_MISSING_CLOSING_QUOTE);
	/* An escaped quote does not terminate the string.  */
	parse_fails (f, "\"abc\\\"", PERR_MISSING_CLOSING_QUOTE);
	parse_fails (f, "1&\"abc", PERR_MISSING_CLOSING_QUOTE);

	fixture_free (f);
}

static void
test_error_literals (void)
{
	ParserFixture *f = fixture_new ();
	int e;

	/* Every standard error must parse from its (untranslated) name to the
	 * matching error value, and print back as that name.  Letter case is
	 * not exercised: the lexer keeps the text as written, so "#null!" is a
	 * custom error rather than #NULL!.  */
	for (e = 0; e < GNM_ERROR_UNKNOWN; e++) {
		char const *name = value_error_name ((GnmStdError)e, FALSE);
		GnmExprTop const *texpr;
		GnmValue const *value;
		char *printed;

		/* #GETTING_DATA is an internal "pending" marker, not something
		 * that can be written in a formula.  */
		if (e == GNM_ERROR_GETTING_DATA)
			continue;

		g_assert (name != NULL);
		texpr = parse_ok (f, name);
		value = gnm_expr_top_get_constant (texpr);

		g_assert (value != NULL);
		g_assert_cmpint (value->v_any.type, ==, VALUE_ERROR);
		g_assert_cmpint (value_error_classify (value), ==, e);

		printed = gnm_expr_top_as_string (texpr, &f->pp,
						  gnm_conventions_default);
		g_assert_cmpstr (printed, ==, name);
		g_free (printed);
		gnm_expr_top_unref (texpr);
	}

	/* Unknown error names are accepted as custom error values, and the
	 * printed form must parse back to the same thing.  */
	{
		GnmExprTop const *first = parse_ok (f, "#NOSUCHERROR!");
		GnmValue const *value = gnm_expr_top_get_constant (first);
		char *text;
		GnmExprTop const *second;

		g_assert (value != NULL);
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

	fixture_free (f);
}

/* ------------------------------------------------------------------------- */
/* Operators (chunk 2).  These look at the shape of the parse tree, not at   */
/* what the expressions evaluate to; evaluation is tested elsewhere.	     */
/* ------------------------------------------------------------------------- */

/*
 * Render the operator structure of an expression as an S-expression, e.g.
 * "1+2*3" becomes "(+ 1 (* 2 3))".  Anything that is not an operator
 * (constants, references, function calls, ...) is rendered as text.
 */
static void
shape_append (ParserFixture *f, GString *s, GnmExpr const *expr)
{
	char const *sym = NULL;
	GnmExprOp op = GNM_EXPR_GET_OPER (expr);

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
		shape_append (f, s, expr->binary.value_a);
		g_string_append_c (s, ' ');
		shape_append (f, s, expr->binary.value_b);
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
		shape_append (f, s, expr->unary.value);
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
shape_of (ParserFixture *f, char const *text)
{
	GnmExprTop const *texpr = parse_ok (f, text);
	GString *s = g_string_new (NULL);

	shape_append (f, s, texpr->expr);
	gnm_expr_top_unref (texpr);
	return g_string_free (s, FALSE);
}

static void
assert_shape (ParserFixture *f, char const *text, char const *expected)
{
	char *shape = shape_of (f, text);

	if (strcmp (shape, expected) != 0)
		g_test_message ("\"%s\" has shape %s, expected %s.",
				text, shape, expected);
	g_assert_cmpstr (shape, ==, expected);
	g_free (shape);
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
		/* Multiplicative above additive.  */
		{ "1+2*3",	"(+ 1 (* 2 3))" },
		{ "1*2+3",	"(+ (* 1 2) 3)" },
		{ "1-2/3",	"(- 1 (/ 2 3))" },

		/* Same level: left associative, no matter the mix.  */
		{ "1-2+3",	"(+ (- 1 2) 3)" },
		{ "1+2-3",	"(- (+ 1 2) 3)" },
		{ "8/2/2",	"(/ (/ 8 2) 2)" },
		{ "2*3/4",	"(/ (* 2 3) 4)" },
		{ "2/3*4",	"(* (/ 2 3) 4)" },

		/* Exponentiation above multiplication.  */
		{ "2*3^4",	"(* 2 (^ 3 4))" },
		{ "2^3*4",	"(* (^ 2 3) 4)" },

		/* Concatenation is *below* addition.  */
		{ "1+2&3",	"(& (+ 1 2) 3)" },
		{ "1&2+3",	"(& 1 (+ 2 3))" },
		{ "1*2&3*4",	"(& (* 1 2) (* 3 4))" },
		{ "1&2&3",	"(& (& 1 2) 3)" },

		/* Comparisons are below everything else and left
		 * associative.  */
		{ "1&2=3",	"(= (& 1 2) 3)" },
		{ "1=2&3",	"(= 1 (& 2 3))" },
		{ "1+2<3*4",	"(< (+ 1 2) (* 3 4))" },
		{ "1<2<3",	"(< (< 1 2) 3)" },
		{ "1=2<>3",	"(<> (= 1 2) 3)" },
		{ "1<=2>=3",	"(>= (<= 1 2) 3)" },
		{ "1>2<3",	"(< (> 1 2) 3)" },

		/* Parentheses override all of it, and stay in the tree.  */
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
	/* References are used so that the sign is not folded into a
	 * numeric constant.  */
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		{ "-A1",	"(neg A1)" },
		{ "+A1",	"(plus A1)" },
		{ "--A1",	"(neg (neg A1))" },
		{ "+-A1",	"(plus (neg A1))" },
		{ "-+A1",	"(neg (plus A1))" },

		/* Unary signs bind tighter than any binary operator ... */
		{ "-A1*2",	"(* (neg A1) 2)" },
		{ "-A1+2",	"(+ (neg A1) 2)" },
		{ "-A1&2",	"(& (neg A1) 2)" },
		{ "-A1=2",	"(= (neg A1) 2)" },

		/* ... including exponentiation, in which case the parser
		 * adds explicit parentheses.  */
		{ "-A1^2",	"(^ (paren (neg A1)) 2)" },
		{ "+A1^2",	"(^ (paren (plus A1)) 2)" },
		{ "2^-A1",	"(^ 2 (neg A1))" },

		/* A sign directly after a binary operator is a sign.  */
		{ "1+-A1",	"(+ 1 (neg A1))" },
		{ "1--A1",	"(- 1 (neg A1))" },
		{ "1*-A1",	"(* 1 (neg A1))" },
		{ "1++A1",	"(+ 1 (plus A1))" },

		/* Percent is postfix, binds tighter than exponentiation but
		 * looser than a unary sign.  */
		{ "A1%",	"(% A1)" },
		{ "A1%%",	"(% (% A1))" },
		{ "-A1%",	"(% (neg A1))" },
		{ "A1%^2",	"(^ (% A1) 2)" },
		{ "2^A1%",	"(^ 2 (% A1))" },
		{ "1+A1%",	"(+ 1 (% A1))" },
		{ "A1%*2",	"(* (% A1) 2)" }
	};
	ParserFixture *f = fixture_new ();
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		assert_shape (f, cases[i].text, cases[i].shape);

	/* With a numeric constant the sign is folded into the constant.  */
	{
		GnmExprTop const *texpr = parse_ok (f, "-5");
		GnmValue const *value;

		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
		value = gnm_expr_top_get_constant (texpr);
		g_assert_cmpfloat_with_epsilon (value_get_as_float (value),
						-5, 1e-12);
		gnm_expr_top_unref (texpr);

		/* A plus sign is not folded away.  */
		texpr = parse_ok (f, "+5");
		g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_UNARY_PLUS);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

static void
test_intersection_and_space (void)
{
	static struct {
		char const *text;
		char const *shape;
	} const cases[] = {
		/* Space is the intersection operator ... */
		{ "A1:B2 B2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1:B2  B2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1:B2\tB2:C3",	"(isect A1:B2 B2:C3)" },
		{ "A1 B1",		"(isect A1 B1)" },

		/* ... left associative ... */
		{ "A1:B2 B2:C3 C3:D4",
		  "(isect (isect A1:B2 B2:C3) C3:D4)" },

		/* ... and tighter than every arithmetic operator.  */
		{ "A1:B2 B2:C3+1",	"(+ (isect A1:B2 B2:C3) 1)" },
		{ "1+A1:B2 B2:C3",	"(+ 1 (isect A1:B2 B2:C3))" },
		{ "-A1:B2 B2:C3",	"(neg (isect A1:B2 B2:C3))" },
		{ "A1:B2 B2:C3%",	"(% (isect A1:B2 B2:C3))" },
		{ "A1:B2 B2:C3=1",	"(= (isect A1:B2 B2:C3) 1)" },

		/* Space next to a binary operator is not an intersection,
		 * even when the operator could also be a sign.  */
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

	/* The operands are the two ranges, as range constants.  */
	{
		GnmExprTop const *texpr = parse_ok (f, "A1:B2 B2:C3");
		GnmExpr const *expr = texpr->expr;

		g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==,
				 GNM_EXPR_OP_INTERSECT);
		g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a), ==,
				 GNM_EXPR_OP_CONSTANT);
		g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b), ==,
				 GNM_EXPR_OP_CONSTANT);
		gnm_expr_top_unref (texpr);
	}

	fixture_free (f);
}

static void
test_range_ctor_and_sets (void)
{
	ParserFixture *f = fixture_new ();
	GnmExprTop const *texpr;
	GnmExpr const *expr;

	/* A range with a computed endpoint is a range constructor.  */
	texpr = parse_ok (f, "A1:INDEX(A1:A5,2)");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_RANGE_CTOR);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a), ==,
			 GNM_EXPR_OP_CELLREF);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b), ==,
			 GNM_EXPR_OP_FUNCALL);
	gnm_expr_top_unref (texpr);

	texpr = parse_ok (f, "INDEX(A1:A5,1):B2");
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr), ==, GNM_EXPR_OP_RANGE_CTOR);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_a), ==,
			 GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->binary.value_b), ==,
			 GNM_EXPR_OP_CELLREF);
	gnm_expr_top_unref (texpr);

	/* Two plain endpoints are a plain range, not a constructor.  */
	texpr = parse_ok (f, "A1:B2");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_CONSTANT);
	gnm_expr_top_unref (texpr);

	/* A parenthesized comma list is a set (a union of references).  */
	texpr = parse_ok (f, "(A1,B2,C3)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->set.argc, ==, 3);
	gnm_expr_top_unref (texpr);

	/* Inside a call, the comma separates arguments ... */
	texpr = parse_ok (f, "SUM(A1,B2)");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	/* ... unless it is in extra parentheses, which makes one set
	 * argument.  */
	texpr = parse_ok (f, "SUM((A1,B2))");
	g_assert_cmpint (root_oper (texpr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert_cmpint (texpr->expr->func.argc, ==, 1);
	g_assert_cmpint (GNM_EXPR_GET_OPER (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_SET);
	g_assert_cmpint (texpr->expr->func.argv[0]->set.argc, ==, 2);
	gnm_expr_top_unref (texpr);

	fixture_free (f);
}

/* Parse @text and require a call of the function @name with @argc args.  */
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
		char const *unicode_text;	/* %s stands for the operator */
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

	/* The Unicode spellings are the same operators as the ASCII ones,
	 * and print back in the ASCII form.  */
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

	/* Logical operators are sugar for calls of NOT, AND and OR.  */
	utf8[g_unichar_to_utf8 (UNICODE_LOGICAL_NOT_C, utf8)] = 0;
	text = g_strdup_printf ("%sA1", utf8);
	texpr = parse_funcall (f, text, "NOT", 1);
	g_assert_cmpint (GNM_EXPR_GET_OPER (texpr->expr->func.argv[0]), ==,
			 GNM_EXPR_OP_CELLREF);
	gnm_expr_top_unref (texpr);
	g_free (text);

	utf8[g_unichar_to_utf8 (UNICODE_LOGICAL_AND_C, utf8)] = 0;
	text = g_strdup_printf ("A1%sB1", utf8);
	texpr = parse_funcall (f, text, "AND", 2);
	gnm_expr_top_unref (texpr);
	g_free (text);

	/* They are left associative on the same level.  */
	text = g_strdup_printf ("A1%sB1%sC1", utf8, utf8);
	texpr = parse_funcall (f, text, "AND", 2);
	expr = texpr->expr;
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->func.argv[0]), ==,
			 GNM_EXPR_OP_FUNCALL);
	g_assert (gnm_expr_get_func_def (expr->func.argv[0]) ==
		  gnm_func_lookup ("AND", NULL));
	g_assert_cmpint (GNM_EXPR_GET_OPER (expr->func.argv[1]), ==,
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
		/* Operators from other languages are not operators here.  */
		"1==2", "1!=2", "1&&2", "1||2", "!TRUE", "1<<2", "1>>2",
		"1**2",

		/* Misordered comparison operators.  */
		"1=>2", "1=<2", "1><2",

		/* Missing operands.  */
		"1+", "1-", "1*", "1/", "1^", "1&", "1<", "1<=", "1<>",
		"*2", "/2", "^2", "&2", "<2", "=2", ">=2", "<>2",
		"+", "-", "%", "*",
		"1*/2", "1^*2", "1&*2",

		/* Empty or misplaced parentheses.  */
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
	/* The printer parenthesizes a sign applied directly to another sign,
	 * and a percent applied directly to another percent, so the first
	 * print of these is a normalization and the reparsed tree has an
	 * extra parenthesis node.  What must hold is that the printed form
	 * is then stable.  */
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

		/* The printed form is a fixed point.  */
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

/* ------------------------------------------------------------------------- */

static void
register_parser_tests (void)
{
	g_test_add_func ("/parser/constants", test_constants);
	g_test_add_func ("/parser/precedence", test_precedence);
	g_test_add_func ("/parser/unary-exponent", test_unary_exponent);
	g_test_add_func ("/parser/evaluation", test_evaluation);
	g_test_add_func ("/parser/cellrefs", test_cellrefs);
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
