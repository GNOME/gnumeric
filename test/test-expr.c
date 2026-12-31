/*
 * test-expr.c: Tests for the Gnumeric expression API.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /expr/.
 *
 * The point of these tests is to exercise the constructs in expr.h:
 * constructors, accessors, walking, copying, printing, and relocation.
 * Evaluation itself is tested elsewhere.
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
#include <ranges.h>
#include <numbers.h>
#include <gnumeric-conf.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	GnmParsePos pp;
} ExprFixture;

static ExprFixture *
fixture_new (void)
{
	ExprFixture *f = g_new0 (ExprFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	parse_pos_init (&f->pp, f->wb, f->sheet, 0, 0);

	return f;
}

static void
fixture_free (ExprFixture *f)
{
	g_object_unref (f->wb);
	g_free (f);
}

static Sheet *
fixture_add_sheet (ExprFixture *f, char const *name)
{
	Sheet *sheet = workbook_sheet_add (f->wb, -1,
					   GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	if (name)
		g_object_set (sheet, "name", name, NULL);
	return sheet;
}

// Parse @text at the fixture's position and require success.
static GnmExprTop const *
parse_ok (ExprFixture *f, char const *text)
{
	GnmParseError perr;
	GnmExprTop const *texpr;

	parse_error_init (&perr);
	texpr = gnm_expr_parse_str (text, &f->pp, GNM_EXPR_PARSE_DEFAULT,
				    gnm_conventions_default, &perr);

	if (texpr == NULL) {
		g_test_message ("Failed to parse \"%s\": %s", text,
				(perr.err != NULL && perr.err->message != NULL)
				? perr.err->message : "(no error message)");
		g_assert_nonnull (texpr);
	}

	parse_error_free (&perr);
	return texpr;
}

static char *
top_text (ExprFixture *f, GnmExprTop const *texpr)
{
	return gnm_expr_top_as_string (texpr, &f->pp, gnm_conventions_default);
}

static void
assert_top_text (ExprFixture *f, GnmExprTop const *texpr, char const *expected)
{
	char *text = top_text (f, texpr);

	if (strcmp (text, expected) != 0)
		g_test_message ("Expression printed as \"%s\", expected \"%s\".",
				text, expected);
	g_assert_cmpstr (text, ==, expected);
	g_free (text);
}

static GnmExpr const *
new_int (int i)
{
	return gnm_expr_new_constant (value_new_int (i));
}

static GnmExpr const *
new_cellref (ExprFixture *f, int col, int row)
{
	GnmCellRef cr;

	gnm_cellref_init (&cr, f->sheet, col, row, TRUE);
	return gnm_expr_new_cellref (&cr);
}

// Define the name @name as @text, in the scope of @sheet (or the
// workbook when @sheet is NULL).
static GnmNamedExpr *
fixture_add_name (ExprFixture *f, Sheet *sheet,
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

// -------------------------------------------------------------------------
// Constants
// -------------------------------------------------------------------------

static void
test_constant (void)
{
	ExprFixture *f = fixture_new ();
	GnmExpr const *expr;
	GnmExpr const *copy;
	GnmValue const *value;
	char *text;

	expr = gnm_expr_new_constant (value_new_int (42));
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_CONSTANT);
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_GET_OPER (expr));
	g_assert (!gnm_expr_is_empty (expr));
	g_assert (!gnm_expr_is_rangeref (expr));
	g_assert_null (gnm_expr_get_range (expr));
	g_assert_null (gnm_expr_get_name (expr));
	g_assert_null (gnm_expr_get_cellref (expr));

	value = gnm_expr_get_constant (expr);
	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat (value_get_as_float (value), ==, 42);

	copy = gnm_expr_copy (expr);
	g_assert (copy != expr);
	g_assert (gnm_expr_equal (expr, copy));
	g_assert (gnm_expr_equal (copy, expr));
	g_assert (gnm_expr_equal (NULL, NULL));
	g_assert (!gnm_expr_equal (expr, NULL));
	g_assert (!gnm_expr_equal (NULL, expr));
	gnm_expr_free (copy);

	text = gnm_expr_as_string (expr, &f->pp, gnm_conventions_default);
	g_assert_cmpstr (text, ==, "42");
	g_free (text);

	gnm_expr_free (expr);

	// An empty value makes an empty expression.
	expr = gnm_expr_new_constant (value_new_empty ());
	g_assert (gnm_expr_is_empty (expr));
	gnm_expr_free (expr);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Unary and binary expressions
// -------------------------------------------------------------------------

static void
test_unary (void)
{
	ExprFixture *f = fixture_new ();
	GnmExpr const *inner;
	GnmExpr const *expr;
	GnmExpr const *copy;
	GnmExpr const *paren;
	GnmValue *value;

	// -5
	inner = gnm_expr_new_constant (value_new_int (5));
	expr = gnm_expr_new_unary (GNM_EXPR_OP_UNARY_NEG, inner);
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_UNARY_NEG);
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_UNARY_NEG);
	g_assert (gnm_expr_get_unary (expr) == inner);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_unary (expr)), ==,
			 GNM_EXPR_OP_CONSTANT);
	g_assert_null (gnm_expr_get_unary (inner));

	{
		GnmExprTop const *te = gnm_expr_top_new (gnm_expr_copy (expr));

		assert_top_text (f, te, "-5");
		gnm_expr_top_unref (te);
	}

	copy = gnm_expr_copy (expr);
	g_assert (gnm_expr_equal (expr, copy));
	gnm_expr_free (copy);

	// +5
	copy = gnm_expr_new_unary (GNM_EXPR_OP_UNARY_PLUS,
				   gnm_expr_new_constant (value_new_int (5)));
	g_assert_cmpint (gnm_expr_get_oper (copy), ==,
			 GNM_EXPR_OP_UNARY_PLUS);
	gnm_expr_free (copy);

	// 50%
	copy = gnm_expr_new_unary (GNM_EXPR_OP_PERCENTAGE,
				   gnm_expr_new_constant (value_new_int (50)));
	g_assert_cmpint (gnm_expr_get_oper (copy), ==, GNM_EXPR_OP_PERCENTAGE);
	{
		GnmExprTop const *te = gnm_expr_top_new (gnm_expr_copy (copy));

		assert_top_text (f, te, "50%");
		gnm_expr_top_unref (te);
	}
	gnm_expr_free (copy);

	// Parentheses are plain unary expressions and unwrap from outside.
	paren = gnm_expr_new_unary (GNM_EXPR_OP_PAREN, gnm_expr_copy (expr));
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_unwrap_paren (paren)), ==,
			 GNM_EXPR_OP_UNARY_NEG);
	g_assert (gnm_expr_unwrap_paren (NULL) == NULL);
	g_assert (gnm_expr_unwrap_paren (expr) == expr);
	gnm_expr_free (paren);

	// A parenthesized reference still counts as a reference.
	paren = gnm_expr_new_unary (GNM_EXPR_OP_PAREN, new_cellref (f, 3, 4));
	g_assert (gnm_expr_is_rangeref (paren));
	value = gnm_expr_get_range (paren);
	g_assert_nonnull (value);
	{
		GnmRangeRef const *rr = value_get_rangeref (value);

		g_assert_cmpint (rr->a.col, ==, 3);
		g_assert_cmpint (rr->a.row, ==, 4);
		g_assert_cmpint (rr->b.col, ==, 3);
		g_assert_cmpint (rr->b.row, ==, 4);
	}
	value_release (value);
	gnm_expr_free (paren);

	gnm_expr_free (expr);
	fixture_free (f);
}

static void
test_binary (void)
{
	ExprFixture *f = fixture_new ();
	GnmExpr const *mul;
	GnmExpr const *expr;
	GnmExpr const *same;
	GnmValue *value;

	// 1+2*3
	mul = gnm_expr_new_binary (new_int (2), GNM_EXPR_OP_MULT,
				   new_int (3));
	expr = gnm_expr_new_binary (new_int (1), GNM_EXPR_OP_ADD, mul);
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_ADD);
	g_assert (gnm_expr_get_binary_r (expr) == mul);
	g_assert_cmpfloat
		(value_get_as_float (gnm_expr_get_constant
				     (gnm_expr_get_binary_l (expr))), ==, 1);
	g_assert_null (gnm_expr_get_binary_l (gnm_expr_get_binary_l (expr)));
	{
		GnmExprTop const *te = gnm_expr_top_new (gnm_expr_copy (expr));

		assert_top_text (f, te, "1+2*3");
		gnm_expr_top_unref (te);
	}

	// The same tree built separately compares equal.
	mul = gnm_expr_new_binary (new_int (2), GNM_EXPR_OP_MULT,
				   new_int (3));
	same = gnm_expr_new_binary (new_int (1), GNM_EXPR_OP_ADD, mul);
	g_assert (gnm_expr_equal (expr, same));
	gnm_expr_free (same);

	// A different operator does not.
	same = gnm_expr_new_binary (new_int (1), GNM_EXPR_OP_SUB, new_int (6));
	g_assert (!gnm_expr_equal (expr, same));
	gnm_expr_free (same);

	gnm_expr_free (expr);

	// (1+2)*3 needs parentheses when printed.
	expr = gnm_expr_new_binary (
		gnm_expr_new_binary (new_int (1), GNM_EXPR_OP_ADD, new_int (2)),
		GNM_EXPR_OP_MULT, new_int (3));
	{
		GnmExprTop const *te = gnm_expr_top_new (gnm_expr_copy (expr));

		assert_top_text (f, te, "(1+2)*3");
		gnm_expr_top_unref (te);
	}
	gnm_expr_free (expr);

	// Two cell references make a plain range constant...
	expr = gnm_expr_new_range_ctor (new_cellref (f, 0, 0),
					new_cellref (f, 1, 1));
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_CONSTANT);
	g_assert (gnm_expr_is_rangeref (expr));
	value = gnm_expr_get_range (expr);
	g_assert_nonnull (value);
	{
		GnmRangeRef const *rr = value_get_rangeref (value);

		g_assert_cmpint (rr->a.col, ==, 0);
		g_assert_cmpint (rr->a.row, ==, 0);
		g_assert_cmpint (rr->b.col, ==, 1);
		g_assert_cmpint (rr->b.row, ==, 1);
	}
	value_release (value);
	gnm_expr_free (expr);

	// ... but a computed endpoint stays a range constructor.
	expr = gnm_expr_new_range_ctor (new_cellref (f, 0, 0), new_int (1));
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_RANGE_CTOR);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_l (expr)), ==,
			 GNM_EXPR_OP_CELLREF);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_binary_r (expr)), ==,
			 GNM_EXPR_OP_CONSTANT);
	g_assert (gnm_expr_is_rangeref (expr));
	g_assert_null (gnm_expr_get_range (expr));
	{
		GnmExprTop const *te = gnm_expr_top_new (gnm_expr_copy (expr));

		assert_top_text (f, te, "Sheet1!A1:1");
		gnm_expr_top_unref (te);
	}
	gnm_expr_free (expr);

	// Intersections are binary expressions too.
	expr = gnm_expr_new_binary (new_cellref (f, 0, 0),
				    GNM_EXPR_OP_INTERSECT,
				    new_cellref (f, 0, 0));
	g_assert_cmpint (gnm_expr_get_oper (expr), ==,
			 GNM_EXPR_OP_INTERSECT);
	g_assert (gnm_expr_is_rangeref (expr));
	gnm_expr_free (expr);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Function calls
// -------------------------------------------------------------------------

static void
test_funcall (void)
{
	ExprFixture *f = fixture_new ();
	GnmFunc *fn_sum = gnm_func_lookup ("sum", NULL);
	GnmFunc *fn_table = gnm_func_lookup ("table", NULL);
	GnmExpr const *expr;
	GnmExpr const *same;
	GnmExprList *args;
	GnmExprTop const *te;

	g_assert_nonnull (fn_sum);
	g_assert_nonnull (fn_table);

	// SUM(1,2)
	expr = gnm_expr_new_funcall2 (fn_sum, new_int (1), new_int (2));
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_FUNCALL);
	g_assert (gnm_expr_get_func_def (expr) == fn_sum);
	g_assert_cmpint (expr->func.argc, ==, 2);
	g_assert (gnm_expr_get_func_arg (expr, 0) == expr->func.argv[0]);
	g_assert (gnm_expr_get_func_arg (expr, 1) == expr->func.argv[1]);
	{
		GnmExprConstPtr const *argv;
		int argc;

		argv = gnm_expr_get_func_argv (expr, &argc);
		g_assert_nonnull (argv);
		g_assert_cmpint (argc, ==, 2);
		g_assert (argv[0] == gnm_expr_get_func_arg (expr, 0));
		g_assert (argv[1] == gnm_expr_get_func_arg (expr, 1));
		g_assert (gnm_expr_get_func_argv (expr, NULL) == argv);
		g_assert_null (gnm_expr_get_func_def (argv[0]));
	}

	same = gnm_expr_new_funcall2 (fn_sum, new_int (1), new_int (2));
	g_assert (gnm_expr_equal (expr, same));
	gnm_expr_free (same);
	same = gnm_expr_new_funcall2 (fn_sum, new_int (3), new_int (2));
	g_assert (!gnm_expr_equal (expr, same));
	gnm_expr_free (same);

	te = gnm_expr_top_new (gnm_expr_copy (expr));
	assert_top_text (f, te, "sum(1,2)");
	g_assert (gnm_expr_top_first_funcall (te) == te->expr);
	gnm_expr_top_unref (te);
	gnm_expr_free (expr);

	// The 1-, 3-, 4-, and 5-argument constructors.
	expr = gnm_expr_new_funcall1 (fn_sum, new_int (5));
	g_assert_cmpint (expr->func.argc, ==, 1);
	gnm_expr_free (expr);

	expr = gnm_expr_new_funcall3 (fn_sum, new_int (1), new_int (2),
				      new_int (3));
	g_assert_cmpint (expr->func.argc, ==, 3);
	gnm_expr_free (expr);

	expr = gnm_expr_new_funcall4 (fn_sum, new_int (1), new_int (2),
				      new_int (3), new_int (4));
	g_assert_cmpint (expr->func.argc, ==, 4);
	gnm_expr_free (expr);

	expr = gnm_expr_new_funcall5 (fn_sum, new_int (1), new_int (2),
				      new_int (3), new_int (4), new_int (5));
	g_assert_cmpint (expr->func.argc, ==, 5);
	gnm_expr_free (expr);

	// The list-based constructor.
	args = NULL;
	args = gnm_expr_list_append (args, new_int (4));
	args = gnm_expr_list_append (args, new_int (5));
	args = gnm_expr_list_append (args, new_int (6));
	expr = gnm_expr_new_funcall (fn_sum, args);
	g_assert_cmpint (expr->func.argc, ==, 3);
	g_assert_cmpint (gnm_expr_get_oper (gnm_expr_get_func_arg (expr, 2)), ==,
			 GNM_EXPR_OP_CONSTANT);
	gnm_expr_free (expr);

	// Subtotals and volatility are recognised anywhere in the tree.
	te = parse_ok (f, "SUM(1,SUBTOTAL(9,A1:A3))");
	g_assert (gnm_expr_contains_subtotal (te->expr));
	g_assert (gnm_expr_top_contains_subtotal (te));
	g_assert (!gnm_expr_top_is_volatile (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "1+ABS(-2)");
	g_assert (!gnm_expr_top_is_volatile (te));
	g_assert (!gnm_expr_contains_subtotal (te->expr));
	{
		GnmExpr const *first = gnm_expr_top_first_funcall (te);

		g_assert_nonnull (first);
		g_assert (first == gnm_expr_get_binary_r (te->expr));
	}
	gnm_expr_top_unref (te);

	te = parse_ok (f, "1+2");
	g_assert_null (gnm_expr_top_first_funcall (te));
	gnm_expr_top_unref (te);

	// TABLE(...) is recognised as a data-table call.
	{
		GnmCellPos c_in;
		GnmCellPos r_in;

		expr = gnm_expr_new_funcall2 (fn_table, new_cellref (f, 0, 0),
					      new_cellref (f, 1, 1));
		g_assert (gnm_expr_is_data_table (expr, &c_in, &r_in));
		g_assert_cmpint (r_in.col, ==, 0);
		g_assert_cmpint (r_in.row, ==, 0);
		g_assert_cmpint (c_in.col, ==, 1);
		g_assert_cmpint (c_in.row, ==, 1);
		g_assert (gnm_expr_is_data_table (expr, NULL, NULL));
		gnm_expr_free (expr);
	}

	expr = gnm_expr_new_funcall1 (fn_sum, new_int (1));
	g_assert (!gnm_expr_is_data_table (expr, NULL, NULL));
	gnm_expr_free (expr);
	expr = new_int (1);
	g_assert (!gnm_expr_is_data_table (expr, NULL, NULL));
	gnm_expr_free (expr);

	// IF with a constant condition simplifies to the chosen branch.
	te = parse_ok (f, "IF(TRUE,10,20)");
	expr = gnm_expr_simplify_if (te->expr);
	g_assert_nonnull (expr);
	same = new_int (10);
	g_assert (gnm_expr_equal (expr, same));
	gnm_expr_free (same);
	gnm_expr_free (expr);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "IF(FALSE,10,20)");
	expr = gnm_expr_simplify_if (te->expr);
	g_assert_nonnull (expr);
	same = new_int (20);
	g_assert (gnm_expr_equal (expr, same));
	gnm_expr_free (same);
	gnm_expr_free (expr);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "IF(1=1,10,20)");
	g_assert_null (gnm_expr_simplify_if (te->expr));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "IF(TRUE,10)");
	g_assert_null (gnm_expr_simplify_if (te->expr));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SUM(1,2)");
	g_assert_null (gnm_expr_simplify_if (te->expr));
	gnm_expr_top_unref (te);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Cell references and names
// -------------------------------------------------------------------------

static void
test_cellref (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprTop const *te;
	GnmCellRef const *ref;
	GnmCellRef cr;
	GnmExpr const *expr;
	GnmValue *value;

	// A parsed plain reference.
	te = parse_ok (f, "E2");
	g_assert (gnm_expr_top_is_rangeref (te));
	g_assert (!gnm_expr_is_empty (te->expr));
	g_assert_null (gnm_expr_top_get_constant (te));
	ref = gnm_expr_top_get_cellref (te);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 4);
	g_assert_cmpint (ref->row, ==, 1);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);

	// A single reference is a singleton range.
	value = gnm_expr_top_get_range (te);
	g_assert_nonnull (value);
	{
		GnmRangeRef const *rr = value_get_rangeref (value);

		g_assert_cmpint (rr->a.col, ==, 4);
		g_assert_cmpint (rr->a.row, ==, 1);
		g_assert_cmpint (rr->b.col, ==, 4);
		g_assert_cmpint (rr->b.row, ==, 1);
	}
	value_release (value);
	gnm_expr_top_unref (te);

	// A hand-built reference with mixed relative flags.
	gnm_cellref_init (&cr, f->sheet, 3, 4, FALSE);
	g_assert_cmpint (cr.col_relative, ==, 0);
	g_assert_cmpint (cr.row_relative, ==, 0);
	cr.row_relative = TRUE;

	expr = gnm_expr_new_cellref (&cr);
	ref = gnm_expr_get_cellref (expr);
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 3);
	g_assert_cmpint (ref->row, ==, 4);
	g_assert_cmpint (ref->col_relative, ==, 0);
	g_assert_cmpint (ref->row_relative, ==, 1);
	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_CELLREF);
	gnm_expr_free (expr);

	// Lookup helpers return NULL for a different kind of expression.
	expr = new_int (1);
	g_assert_null (gnm_expr_get_cellref (expr));
	g_assert_nonnull (gnm_expr_get_constant (expr));
	g_assert_null (gnm_expr_get_name (expr));
	gnm_expr_free (expr);

	fixture_free (f);
}

static void
test_name (void)
{
	ExprFixture *f = fixture_new ();
	GnmNamedExpr *nexpr;
	GnmNamedExpr const *got;
	GnmExprTop const *te;
	GnmExpr const *expr;
	GnmValue *value;

	nexpr = fixture_add_name (f, NULL, "One", "A1:A3");
	te = parse_ok (f, "One");
	g_assert_cmpint (gnm_expr_get_oper (te->expr), ==, GNM_EXPR_OP_NAME);
	g_assert_null (gnm_expr_get_constant (te->expr));
	g_assert_null (gnm_expr_get_cellref (te->expr));
	got = gnm_expr_get_name (te->expr);
	g_assert (got == nexpr);
	g_assert_cmpstr (expr_name_name (got), ==, "One");

	// A name carrying a range counts as a reference.
	g_assert (gnm_expr_is_rangeref (te->expr));
	value = gnm_expr_get_range (te->expr);
	g_assert_nonnull (value);
	{
		GnmRangeRef const *rr = value_get_rangeref (value);

		g_assert_cmpint (rr->a.col, ==, 0);
		g_assert_cmpint (rr->a.row, ==, 0);
		g_assert_cmpint (rr->b.col, ==, 0);
		g_assert_cmpint (rr->b.row, ==, 2);
	}
	value_release (value);

	// Copying a name expression keeps pointing at the name.
	expr = gnm_expr_copy (te->expr);
	g_assert (gnm_expr_equal (expr, te->expr));
	g_assert (gnm_expr_get_name (expr) == nexpr);
	gnm_expr_free (expr);

	gnm_expr_top_unref (te);

	// Unwrapping follows parentheses and active names.
	{
		GnmValue const *v;

		fixture_add_name (f, NULL, "Two", "(One)");
		te = parse_ok (f, "((Two))");

		expr = gnm_expr_unwrap_paren_and_name (te->expr);
		g_assert_cmpint (gnm_expr_get_oper (expr), ==,
				 GNM_EXPR_OP_CONSTANT);
		v = gnm_expr_get_constant (expr);
		g_assert_nonnull (v);
		g_assert_cmpint (v->v_any.type, ==, VALUE_CELLRANGE);
		g_assert_null (gnm_expr_unwrap_paren_and_name (NULL));

		gnm_expr_top_unref (te);
	}

	// An active name without an expression is a broken reference,
	// not a crash.
	{
		GnmNamedExpr *broken = fixture_add_name (f, NULL, "Broken", "A1");
		GnmEvalPos ep;
		GnmValue *res;

		expr = gnm_expr_new_range_ctor (
			gnm_expr_new_name (broken, NULL, f->wb),
			new_cellref (f, 0, 0));
		g_assert_cmpint (gnm_expr_get_oper (expr), ==,
				 GNM_EXPR_OP_RANGE_CTOR);
		te = gnm_expr_top_new (expr);

		expr_name_set_expr (broken, NULL);

		eval_pos_init_sheet (&ep, f->sheet);
		res = gnm_expr_top_eval (te, &ep,
					 GNM_EXPR_EVAL_PERMIT_NON_SCALAR);
		g_assert_nonnull (res);
		g_assert_cmpint (res->v_any.type, ==, VALUE_ERROR);
		g_assert_cmpint (value_error_classify (res), ==, GNM_ERROR_REF);
		value_release (res);
		gnm_expr_top_unref (te);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Positions other than A1
// -------------------------------------------------------------------------

static void
test_positions (void)
{
	ExprFixture *f = fixture_new ();
	GnmEvalPos ep;
	GnmExprTop const *te;
	GnmCellRef const *ref;
	GnmRangeRef const *rr;
	GnmValue *value;

	// Parsing at C3 stores plain references as offsets from there.
	parse_pos_init (&f->pp, f->wb, f->sheet, 2, 2);
	te = parse_ok (f, "B1+$D$4");
	g_assert_cmpint (gnm_expr_get_oper (te->expr), ==, GNM_EXPR_OP_ADD);

	ref = gnm_expr_get_cellref (gnm_expr_get_binary_l (te->expr));
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, -1);
	g_assert_cmpint (ref->row, ==, -2);
	g_assert (ref->col_relative);
	g_assert (ref->row_relative);

	ref = gnm_expr_get_cellref (gnm_expr_get_binary_r (te->expr));
	g_assert_nonnull (ref);
	g_assert_cmpint (ref->col, ==, 3);
	g_assert_cmpint (ref->row, ==, 3);
	g_assert (!ref->col_relative);
	g_assert (!ref->row_relative);

	// Printing at the parse position round-trips.
	assert_top_text (f, te, "B1+$D$4");

	// Evaluation resolves the offsets against the eval position.
	eval_pos_init_sheet (&ep, f->sheet);
	ep.eval.col = 2;
	ep.eval.row = 2;
	value = gnm_expr_eval (gnm_expr_get_binary_l (te->expr), &ep,
			       GNM_EXPR_EVAL_WANT_REF);
	g_assert_cmpint (value->v_any.type, ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (value);
	g_assert_cmpint (rr->a.col, ==, 1);
	g_assert_cmpint (rr->a.row, ==, 0);
	value_release (value);

	// A different eval position moves the relative reference with it.
	ep.eval.col = 3;
	ep.eval.row = 3;
	value = gnm_expr_eval (gnm_expr_get_binary_l (te->expr), &ep,
			       GNM_EXPR_EVAL_WANT_REF);
	rr = value_get_rangeref (value);
	g_assert_cmpint (rr->a.col, ==, 2);
	g_assert_cmpint (rr->a.row, ==, 1);
	value_release (value);

	// Absolute references stay put whatever the eval position.
	value = gnm_expr_eval (gnm_expr_get_binary_r (te->expr), &ep,
			       GNM_EXPR_EVAL_WANT_REF);
	rr = value_get_rangeref (value);
	g_assert_cmpint (rr->a.col, ==, 3);
	g_assert_cmpint (rr->a.row, ==, 3);
	value_release (value);

	gnm_expr_top_unref (te);
	fixture_free (f);
}

// -------------------------------------------------------------------------
// Sets and expression lists
// -------------------------------------------------------------------------

static void
test_set (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprList *list = NULL;
	GnmExpr const *expr;
	GnmExprTop const *te;
	char *text;

	// Build (A1,B2) from scratch.
	list = gnm_expr_list_append (list, new_cellref (f, 0, 0));
	list = gnm_expr_list_append (list, new_cellref (f, 1, 1));
	expr = gnm_expr_new_set (list);

	g_assert_cmpint (gnm_expr_get_oper (expr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (expr->set.argc, ==, 2);
	g_assert (gnm_expr_is_rangeref (expr));
	g_assert_null (gnm_expr_get_range (expr));
	{
		GnmExprConstPtr const *argv;
		int argc;

		argv = gnm_expr_get_set (expr, &argc);
		g_assert_nonnull (argv);
		g_assert_cmpint (argc, ==, 2);
		g_assert (argv[0] == expr->set.argv[0]);
		g_assert (argv[1] == expr->set.argv[1]);
		g_assert (gnm_expr_get_set (expr, NULL) == argv);
	}
	gnm_expr_free (expr);

	{
		GnmExpr const *one = new_int (1);
		GnmExpr const *empty = gnm_expr_new_set (NULL);
		GnmExprConstPtr const *argv;
		int argc = -1;

		g_assert_null (gnm_expr_get_set (one, &argc));
		g_assert_cmpint (argc, ==, 0);

		argv = gnm_expr_get_set (empty, &argc);
		g_assert_nonnull (argv);
		g_assert_cmpint (argc, ==, 0);

		gnm_expr_free (empty);
		gnm_expr_free (one);
	}

	// A parsed set prints as a plain comma list.
	te = parse_ok (f, "(A1,B2)");
	g_assert_cmpint (gnm_expr_get_oper (te->expr), ==, GNM_EXPR_OP_SET);
	g_assert_cmpint (te->expr->set.argc, ==, 2);
	text = gnm_expr_top_multiple_as_string (te, &f->pp,
						gnm_conventions_default);
	g_assert_cmpstr (text, ==, "A1,B2");
	g_free (text);
	gnm_expr_top_unref (te);

	fixture_free (f);
}

static void
test_list (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprList *list = NULL;
	GnmExprList *copy;
	GnmConventionsOut out;
	GnmExprConstPtr argv[2];

	// append/prepend and length.
	list = gnm_expr_list_append (list, new_int (2));
	g_assert_cmpint (gnm_expr_list_length (list), ==, 1);
	list = gnm_expr_list_prepend (list, new_int (1));
	g_assert_cmpint (gnm_expr_list_length (list), ==, 2);
	g_assert_cmpfloat
		(value_get_as_float (gnm_expr_get_constant (list->data)), ==, 1);

	// A copy is deep.
	copy = gnm_expr_list_copy (list);
	g_assert_cmpint (gnm_expr_list_length (copy), ==, 2);
	g_assert (copy->data != list->data);
	g_assert (gnm_expr_equal (copy->data, list->data));
	g_assert (copy->next->data != list->next->data);
	g_assert (gnm_expr_equal (copy->next->data, list->next->data));
	gnm_expr_list_unref (copy);

	// unref frees the expressions, free only the spine.
	gnm_expr_list_unref (list);

	// Rendering a list of expressions.
	argv[0] = new_int (1);
	argv[1] = new_int (2);
	out.accum = g_string_new (NULL);
	out.pp = &f->pp;
	out.convs = gnm_conventions_default;
	gnm_expr_list_as_string (2, argv, &out);
	g_assert_cmpstr (out.accum->str, ==, "(1,2)");
	g_string_free (out.accum, TRUE);
	gnm_expr_free (argv[0]);
	gnm_expr_free (argv[1]);

	// gnm_expr_as_gstring appends to the accumulator.
	{
		GnmExpr const *expr = gnm_expr_new_binary (
			new_int (1), GNM_EXPR_OP_ADD, new_int (2));

		out.accum = g_string_new (NULL);
		gnm_expr_as_gstring (expr, &out);
		g_assert_cmpstr (out.accum->str, ==, "1+2");
		g_string_free (out.accum, TRUE);
		gnm_expr_free (expr);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Walking
// -------------------------------------------------------------------------

typedef struct {
	int count;
} WalkData;

static GnmExpr const *
cb_count_constants (GnmExpr const *expr, GnmExprWalk *data)
{
	if (gnm_expr_get_oper (expr) == GNM_EXPR_OP_CONSTANT)
		((WalkData *)data->user)->count++;
	return NULL;
}

static GnmExpr const *
cb_double_constants (GnmExpr const *expr, GnmExprWalk *data)
{
	if (gnm_expr_get_oper (expr) == GNM_EXPR_OP_CONSTANT) {
		gnm_float f = value_get_as_float (gnm_expr_get_constant (expr));

		((WalkData *)data->user)->count++;
		return gnm_expr_new_constant (value_new_float (2 * f));
	}
	return NULL;
}

static GnmExpr const *
cb_stop (GnmExpr const *expr, GnmExprWalk *data)
{
	((WalkData *)data->user)->count++;
	data->stop = TRUE;
	return NULL;
}

static void
test_walk (void)
{
	ExprFixture *f = fixture_new ();
	GnmExpr const *expr;
	GnmExpr const *res;
	GnmExpr const *expected;
	WalkData data;

	// 1+2+3
	expr = gnm_expr_new_binary (
		gnm_expr_new_binary (new_int (1), GNM_EXPR_OP_ADD, new_int (2)),
		GNM_EXPR_OP_ADD, new_int (3));

	// Counting constants visits the whole tree.
	data.count = 0;
	res = gnm_expr_walk (expr, cb_count_constants, &data);
	g_assert_null (res);
	g_assert_cmpint (data.count, ==, 3);

	// A replacement tree is rebuilt around the replacements: 2+4+6.
	data.count = 0;
	res = gnm_expr_walk (expr, cb_double_constants, &data);
	g_assert_cmpint (data.count, ==, 3);
	g_assert_nonnull (res);
	expected = gnm_expr_new_binary (
		gnm_expr_new_binary (new_int (2), GNM_EXPR_OP_ADD, new_int (4)),
		GNM_EXPR_OP_ADD, new_int (6));
	g_assert (gnm_expr_equal (res, expected));
	gnm_expr_free (expected);
	gnm_expr_free (res);

	// Stop after the first call.
	data.count = 0;
	res = gnm_expr_walk (expr, cb_stop, &data);
	g_assert_cmpint (data.count, ==, 1);
	g_assert_null (res);

	gnm_expr_free (expr);
	fixture_free (f);
}

// -------------------------------------------------------------------------
// Deep walking, i.e., through named expressions
// -------------------------------------------------------------------------

static void
test_walk_deep (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprTop const *te;

	// Plugins are loaded lazily; load the one used for the
	// volatility test.
	{
		GnmFunc *now = gnm_func_lookup ("now", NULL);

		g_assert_nonnull (now);
		gnm_func_load_if_stub (now);
	}

	fixture_add_name (f, NULL, "HasSub", "SUBTOTAL(9,A1:A3)");
	fixture_add_name (f, NULL, "SubChain", "HasSub+A1");
	fixture_add_name (f, NULL, "MyNow", "NOW()");
	fixture_add_name (f, NULL, "NowChain", "MyNow+1");

	// SUBTOTAL is found through one or more names.
	te = parse_ok (f, "HasSub");
	g_assert (gnm_expr_top_contains_subtotal (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SubChain");
	g_assert (gnm_expr_top_contains_subtotal (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SUM(1,2)");
	g_assert (!gnm_expr_top_contains_subtotal (te));
	gnm_expr_top_unref (te);

	// Volatility likewise.
	te = parse_ok (f, "MyNow");
	g_assert (gnm_expr_top_is_volatile (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "NowChain");
	g_assert (gnm_expr_top_is_volatile (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SUM(1,2)");
	g_assert (!gnm_expr_top_is_volatile (te));
	gnm_expr_top_unref (te);

	// Circular definitions are refused at the choke point; the
	// name becomes a broken reference.
	{
		GnmNamedExpr *a = fixture_add_name (f, NULL, "CycA", "A1");
		GnmExprTop const *tmp;

		fixture_add_name (f, NULL, "CycB", "CycA");
		tmp = parse_ok (f, "CycB");
		expr_name_set_expr (a, tmp);	/* CycA -> CycB -> CycA */

		g_assert_nonnull (a->texpr);
		g_assert (gnm_expr_top_is_err (a->texpr, GNM_ERROR_REF));

		// A name cannot be defined in terms of itself either.
		tmp = parse_ok (f, "CycA");
		expr_name_set_expr (a, tmp);
		g_assert (gnm_expr_top_is_err (a->texpr, GNM_ERROR_REF));

		// Creation likewise reports an error.
		{
			GnmParsePos pp;
			char *err = NULL;

			parse_pos_init (&pp, f->wb, NULL, 0, 0);
			tmp = gnm_expr_parse_str ("CycC", &pp,
						  GNM_EXPR_PARSE_DEFAULT,
						  gnm_conventions_default,
						  NULL);
			g_assert_nonnull (tmp);
			g_assert_null (expr_name_add (&pp, "CycC", tmp, &err,
						      NULL));
			g_assert_nonnull (err);
			g_free (err);
		}

		te = parse_ok (f, "CycA");
		g_assert (!gnm_expr_top_contains_subtotal (te));
		g_assert (!gnm_expr_top_is_volatile (te));
		gnm_expr_top_unref (te);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Top-level expressions
// -------------------------------------------------------------------------

static void
test_top (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprTop const *te;
	GnmExprTop const *te2;
	GnmExprTop const *te3;
	GnmValue const *value;
	char *text;

	g_assert_null (gnm_expr_top_new (NULL));

	te = gnm_expr_top_new (gnm_expr_new_constant (value_new_int (7)));
	g_assert (GNM_IS_EXPR_TOP (te));
	g_assert_cmpint (gnm_expr_get_oper (te->expr), ==,
			 GNM_EXPR_OP_CONSTANT);
	g_assert (!gnm_expr_top_is_shared (te));
	g_assert (!gnm_expr_top_is_array (te));
	g_assert (!gnm_expr_top_is_array_corner (te));
	g_assert (!gnm_expr_top_is_array_elem (te, NULL, NULL));

	// Reference counting.
	g_assert (gnm_expr_top_ref (te) == te);
	g_assert (gnm_expr_top_is_shared (te));
	gnm_expr_top_unref (te);
	g_assert (!gnm_expr_top_is_shared (te));

	// Equality and hashing.
	te2 = gnm_expr_top_new_constant (value_new_int (7));
	g_assert (gnm_expr_top_equal (te, te2));
	g_assert_cmpuint (gnm_expr_top_hash (te), ==, gnm_expr_top_hash (te2));
	g_assert_cmpuint (gnm_expr_top_hash (te), !=, 0);
	te3 = gnm_expr_top_new_constant (value_new_int (8));
	g_assert (!gnm_expr_top_equal (te, te3));
	gnm_expr_top_unref (te2);
	gnm_expr_top_unref (te3);
	g_assert (gnm_expr_top_equal (NULL, NULL));
	g_assert (!gnm_expr_top_equal (te, NULL));

	g_assert_null (gnm_expr_top_get_cellref (te));

	value = gnm_expr_top_get_constant (te);
	g_assert_nonnull (value);
	g_assert_cmpfloat (value_get_as_float (value), ==, 7);

	text = top_text (f, te);
	g_assert_cmpstr (text, ==, "7");
	g_free (text);

	gnm_expr_top_unref (te);

	// An empty constant is an empty expression.
	te = gnm_expr_top_new_constant (value_new_empty ());
	g_assert (gnm_expr_is_empty (te->expr));
	gnm_expr_top_unref (te);

	// Error constants.
	te = parse_ok (f, "#DIV/0!");
	g_assert (gnm_expr_top_is_err (te, GNM_ERROR_DIV0));
	g_assert (!gnm_expr_top_is_err (te, GNM_ERROR_REF));
	gnm_expr_top_unref (te);

	// Whole-tree range detection.
	te = parse_ok (f, "A1");
	g_assert (gnm_expr_top_is_rangeref (te));
	gnm_expr_top_unref (te);
	te = parse_ok (f, "1+2");
	g_assert (!gnm_expr_top_is_rangeref (te));
	gnm_expr_top_unref (te);

	fixture_free (f);
}

static void
test_top_array (void)
{
	ExprFixture *f = fixture_new ();
	GnmExprTop const *arg;
	GnmExprTop const *corner;
	GnmExprTop const *transposed;
	GnmExprTop const *elem;
	GnmExpr const *inner;
	GnmEvalPos ep;
	GnmValue *value;
	int cols, rows, x, y;

	// {1,2,3;4,5,6} is parsed as a constant array.
	arg = parse_ok (f, "{1,2,3;4,5,6}");
	inner = gnm_expr_copy (arg->expr);

	corner = gnm_expr_top_new_array_corner (3, 2, inner);
	g_assert (gnm_expr_top_is_array_corner (corner));
	g_assert (gnm_expr_top_is_array (corner));
	g_assert (!gnm_expr_top_is_array_elem (corner, NULL, NULL));
	g_assert (gnm_expr_top_get_array_expr (corner) == inner);
	g_assert_null (gnm_expr_top_get_array_value (corner));
	cols = rows = 0;
	gnm_expr_top_get_array_size (corner, &cols, &rows);
	g_assert_cmpint (cols, ==, 3);
	g_assert_cmpint (rows, ==, 2);

	// Evaluation fills in the whole array for the corner accessor.
	eval_pos_init_sheet (&ep, f->sheet);
	value = gnm_expr_top_eval (corner, &ep,
				   GNM_EXPR_EVAL_PERMIT_NON_SCALAR);
	value_release (value);
	value = gnm_expr_top_get_array_value (corner);
	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_ARRAY);
	g_assert_cmpint (value_area_get_width (value, &ep), ==, 3);
	g_assert_cmpint (value_area_get_height (value, &ep), ==, 2);

	// Transposing swaps the size and copies the expression.
	transposed = gnm_expr_top_transpose (corner);
	g_assert_nonnull (transposed);
	cols = rows = 0;
	gnm_expr_top_get_array_size (transposed, &cols, &rows);
	g_assert_cmpint (cols, ==, 2);
	g_assert_cmpint (rows, ==, 3);
	g_assert (gnm_expr_equal (gnm_expr_top_get_array_expr (transposed),
				  inner));
	g_assert_null (gnm_expr_top_get_array_value (transposed));
	gnm_expr_top_unref (transposed);
	gnm_expr_top_unref (corner);

	// Non-corner array elements carry their offset.
	elem = gnm_expr_top_new_array_elem (1, 2);
	g_assert (gnm_expr_top_is_array (elem));
	g_assert (!gnm_expr_top_is_array_corner (elem));
	x = y = 0;
	g_assert (gnm_expr_top_is_array_elem (elem, &x, &y));
	g_assert_cmpint (x, ==, 1);
	g_assert_cmpint (y, ==, 2);
	transposed = gnm_expr_top_transpose (elem);
	g_assert_nonnull (transposed);
	g_assert (gnm_expr_top_is_array_elem (transposed, &x, &y));
	g_assert_cmpint (x, ==, 2);
	g_assert_cmpint (y, ==, 1);
	gnm_expr_top_unref (transposed);
	gnm_expr_top_unref (elem);

	// Only arrays transpose.
	transposed = gnm_expr_top_transpose (arg);
	g_assert_null (transposed);

	gnm_expr_top_unref (arg);
	fixture_free (f);
}

static void
test_ranges (void)
{
	ExprFixture *f = fixture_new ();
	Sheet *sheet2 = fixture_add_sheet (f, "Sheet2");
	Sheet *sheet3 = fixture_add_sheet (f, "Sheet3");
	GnmExprTop const *te;
	GnmValue *value;
	GSList *ranges;
	GSList *l;

	// gnm_expr_top_get_range.
	te = parse_ok (f, "A1:B2");
	value = gnm_expr_top_get_range (te);
	g_assert_nonnull (value);
	g_assert_cmpint (value->v_any.type, ==, VALUE_CELLRANGE);
	{
		GnmRangeRef const *rr = value_get_rangeref (value);

		g_assert_cmpint (rr->a.col, ==, 0);
		g_assert_cmpint (rr->a.row, ==, 0);
		g_assert_cmpint (rr->b.col, ==, 1);
		g_assert_cmpint (rr->b.row, ==, 1);
	}
	value_release (value);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "((A1))");
	value = gnm_expr_top_get_range (te);
	g_assert_nonnull (value);
	value_release (value);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "1+2");
	g_assert_null (gnm_expr_top_get_range (te));
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SUM(A1:A2)");
	g_assert_null (gnm_expr_top_get_range (te));
	gnm_expr_top_unref (te);

	// gnm_expr_top_get_ranges drops duplicates.
	te = parse_ok (f, "A1+B1+A1");
	ranges = gnm_expr_top_get_ranges (te);
	g_assert_cmpint (g_slist_length (ranges), ==, 2);
	{
		gboolean saw_a1 = FALSE;
		gboolean saw_b1 = FALSE;

		for (l = ranges; l; l = l->next) {
			GnmValue *r = l->data;
			GnmRangeRef const *rr;

			g_assert_cmpint (r->v_any.type, ==, VALUE_CELLRANGE);
			rr = value_get_rangeref (r);
			g_assert_cmpint (rr->a.col, ==, rr->b.col);
			if (rr->a.col == 0)
				saw_a1 = TRUE;
			else if (rr->a.col == 1)
				saw_b1 = TRUE;
			value_release (r);
		}
		g_assert (saw_a1);
		g_assert (saw_b1);
	}
	g_slist_free (ranges);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "SUM(A1:B2,A1:B2)");
	ranges = gnm_expr_top_get_ranges (te);
	g_assert_cmpint (g_slist_length (ranges), ==, 1);
	for (l = ranges; l; l = l->next)
		value_release (l->data);
	g_slist_free (ranges);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "1+2");
	ranges = gnm_expr_top_get_ranges (te);
	g_assert_null (ranges);
	gnm_expr_top_unref (te);

	// Referenced sheets, with explicit sheet names.
	te = parse_ok (f, "Sheet1!A1+Sheet2!B2+Sheet3!C3");
	ranges = gnm_expr_top_referenced_sheets (te);
	g_assert_cmpint (g_slist_length (ranges), ==, 3);
	g_assert_nonnull (g_slist_find (ranges, f->sheet));
	g_assert_nonnull (g_slist_find (ranges, sheet2));
	g_assert_nonnull (g_slist_find (ranges, sheet3));
	g_slist_free (ranges);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "Sheet2!A1:Sheet2!B2");
	ranges = gnm_expr_top_referenced_sheets (te);
	g_assert_cmpint (g_slist_length (ranges), ==, 1);
	g_assert (ranges->data == sheet2);
	g_slist_free (ranges);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "Sheet2!A1:Sheet3!B2");
	ranges = gnm_expr_top_referenced_sheets (te);
	g_assert_cmpint (g_slist_length (ranges), ==, 2);
	g_assert_nonnull (g_slist_find (ranges, sheet2));
	g_assert_nonnull (g_slist_find (ranges, sheet3));
	g_slist_free (ranges);
	gnm_expr_top_unref (te);

	te = parse_ok (f, "1+2");
	ranges = gnm_expr_top_referenced_sheets (te);
	g_assert_null (ranges);
	gnm_expr_top_unref (te);

	fixture_free (f);
}

static void
test_boundingbox (void)
{
	ExprFixture *f = fixture_new ();
	int max_cols = gnm_sheet_get_max_cols (f->sheet);
	int max_rows = gnm_sheet_get_max_rows (f->sheet);
	GnmExprTop const *te;
	GnmRange bound;

	// Relative references constrain where the expression can be moved.
	parse_pos_init (&f->pp, f->wb, f->sheet, 2, 2);
	te = parse_ok (f, "A1+E5");
	gnm_expr_top_get_boundingbox (te, f->sheet, &bound);
	g_assert_cmpint (bound.start.col, ==, 2);
	g_assert_cmpint (bound.start.row, ==, 2);
	g_assert_cmpint (bound.end.col, ==, max_cols - 3);
	g_assert_cmpint (bound.end.row, ==, max_rows - 3);
	gnm_expr_top_unref (te);

	// Constant ranges constrain the same way.
	te = parse_ok (f, "A1:E5");
	gnm_expr_top_get_boundingbox (te, f->sheet, &bound);
	g_assert_cmpint (bound.start.col, ==, 2);
	g_assert_cmpint (bound.start.row, ==, 2);
	g_assert_cmpint (bound.end.col, ==, max_cols - 3);
	g_assert_cmpint (bound.end.row, ==, max_rows - 3);
	gnm_expr_top_unref (te);

	// Absolute references do not constrain anything.
	te = parse_ok (f, "$A$1");
	gnm_expr_top_get_boundingbox (te, f->sheet, &bound);
	g_assert_cmpint (bound.start.col, ==, 0);
	g_assert_cmpint (bound.start.row, ==, 0);
	g_assert_cmpint (bound.end.col, ==, max_cols - 1);
	g_assert_cmpint (bound.end.row, ==, max_rows - 1);
	gnm_expr_top_unref (te);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Relocation
// -------------------------------------------------------------------------

static void
test_relocate (void)
{
	ExprFixture *f = fixture_new ();
	Sheet *sheet2 = fixture_add_sheet (f, "Sheet2");
	GnmExprRelocateInfo rinfo;
	GnmExprTop const *te;
	GnmExprTop const *res;

	// Present only so references to it parse.
	fixture_add_sheet (f, "Sheet3");

	memset (&rinfo, 0, sizeof (rinfo));
	rinfo.reloc_type = GNM_EXPR_RELOCATE_COLS;
	rinfo.origin_sheet = rinfo.target_sheet = f->sheet;
	parse_pos_init (&rinfo.pos, f->wb, f->sheet, 0, 0);
	rinfo.col_offset = 1;
	rinfo.row_offset = 0;
	rinfo.sticky_end = FALSE;
	range_init (&rinfo.origin, 1, 0, 3, 9);

	// Refs inside the origin move; refs outside stay put.
	te = parse_ok (f, "B2+E6+B2:E6");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	g_assert (res != te);
	assert_top_text (f, res, "C2+E6+C2:E6");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// Nothing inside the origin means nothing changes.
	te = parse_ok (f, "Z9+E6");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_null (res);
	gnm_expr_top_unref (te);

	// Deleting columns: first references to the kill zone are
	// invalidated...
	rinfo.reloc_type = GNM_EXPR_RELOCATE_COLS;
	rinfo.col_offset = gnm_sheet_get_max_cols (f->sheet);
	rinfo.sticky_end = TRUE;
	range_init (&rinfo.origin, 1, 0, 2, GNM_DEFAULT_ROWS - 1);

	te = parse_ok (f, "B2+D5");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	{
		GnmExpr const *left = gnm_expr_get_binary_l (res->expr);

		g_assert_cmpint (gnm_expr_get_oper (left), ==,
				 GNM_EXPR_OP_CONSTANT);
		g_assert_cmpint (value_error_classify (left->constant.value), ==,
				 GNM_ERROR_REF);
	}
	assert_top_text (f, res, "#REF!+D5");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// ... then the remaining cells shift.
	rinfo.col_offset = -2;
	range_init (&rinfo.origin, 3, 0, 9, GNM_DEFAULT_ROWS - 1);
	te = parse_ok (f, "D5+A4:A9");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	assert_top_text (f, res, "B5+A4:A9");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// Deleting rows can shorten ranges that stick into the move zone.
	rinfo.reloc_type = GNM_EXPR_RELOCATE_ROWS;
	rinfo.col_offset = 0;
	rinfo.row_offset = -2;
	range_init (&rinfo.origin, 0, 3, GNM_DEFAULT_COLS - 1, 9);
	te = parse_ok (f, "A2:A9+A4+A5");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	assert_top_text (f, res, "A2:A7+A2+A3");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// MOVE_RANGE with an offset, evaluated outside the origin.
	memset (&rinfo, 0, sizeof (rinfo));
	rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	rinfo.origin_sheet = rinfo.target_sheet = f->sheet;
	parse_pos_init (&rinfo.pos, f->wb, f->sheet, 0, 0);
	rinfo.col_offset = 1;
	rinfo.row_offset = 1;
	range_init (&rinfo.origin, 1, 1, 2, 4);
	te = parse_ok (f, "B2+$C$3");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	assert_top_text (f, res, "C3+$D$4");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// Moving an expression to another sheet.
	te = parse_ok (f, "A1+Sheet1!B2+Sheet3!C3");
	res = gnm_expr_top_relocate_sheet (te, f->sheet, sheet2);
	g_assert_nonnull (res);
	assert_top_text (f, res, "A1+Sheet2!B2+Sheet3!C3");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// Unqualified references stay unqualified and the expression is
	// returned unchanged.
	te = parse_ok (f, "A1");
	res = gnm_expr_top_relocate_sheet (te, f->sheet, sheet2);
	g_assert (res == te);
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	// Relocation uses the position the expression was parsed at.
	parse_pos_init (&f->pp, f->wb, f->sheet, 2, 2);
	memset (&rinfo, 0, sizeof (rinfo));
	rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	rinfo.origin_sheet = rinfo.target_sheet = f->sheet;
	parse_pos_init (&rinfo.pos, f->wb, f->sheet, 2, 2);
	rinfo.col_offset = 1;
	rinfo.row_offset = 1;
	range_init (&rinfo.origin, 1, 0, 2, 1);
	te = parse_ok (f, "B1+C2");
	res = gnm_expr_top_relocate (te, &rinfo, FALSE);
	g_assert_nonnull (res);
	assert_top_text (f, res, "C2+D3");
	gnm_expr_top_unref (res);
	gnm_expr_top_unref (te);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// The expression sharer
// -------------------------------------------------------------------------

static void
test_sharer (void)
{
	GnmExprSharer *es = gnm_expr_sharer_new ();
	GnmExprTop const *t1;
	GnmExprTop const *t2;
	GnmExprTop const *s1;
	GnmExprTop const *s2;

	t1 = gnm_expr_top_new_constant (value_new_int (1));
	t2 = gnm_expr_top_new_constant (value_new_int (1));

	s1 = gnm_expr_sharer_share (es, t1);
	g_assert (s1 == t1);
	g_assert (gnm_expr_top_is_shared (s1));

	// The equal second expression is folded into the first.
	s2 = gnm_expr_sharer_share (es, t2);
	g_assert (s2 == s1);

	// Dropping the caller's references leaves the sharer's.
	gnm_expr_top_unref (s2);
	gnm_expr_top_unref (s1);
	gnm_expr_sharer_unref (es);

	// A second round with expressions that do not match.
	es = gnm_expr_sharer_new ();
	s1 = gnm_expr_sharer_share (
		es, gnm_expr_top_new_constant (value_new_int (2)));
	s2 = gnm_expr_sharer_share (
		es, gnm_expr_top_new_constant (value_new_int (3)));
	g_assert (s1 != s2);
	g_assert (gnm_expr_top_is_shared (s1));
	g_assert (gnm_expr_top_is_shared (s2));
	gnm_expr_top_unref (s1);
	gnm_expr_top_unref (s2);
	gnm_expr_sharer_unref (es);
}

// -------------------------------------------------------------------------

static void
register_expr_tests (void)
{
	g_test_add_func ("/expr/constant", test_constant);
	g_test_add_func ("/expr/unary", test_unary);
	g_test_add_func ("/expr/binary", test_binary);
	g_test_add_func ("/expr/funcall", test_funcall);
	g_test_add_func ("/expr/cellref", test_cellref);
	g_test_add_func ("/expr/positions", test_positions);
	g_test_add_func ("/expr/name", test_name);
	g_test_add_func ("/expr/set", test_set);
	g_test_add_func ("/expr/list", test_list);
	g_test_add_func ("/expr/walk", test_walk);
	g_test_add_func ("/expr/walk-deep", test_walk_deep);
	g_test_add_func ("/expr/top", test_top);
	g_test_add_func ("/expr/top-array", test_top_array);
	g_test_add_func ("/expr/ranges", test_ranges);
	g_test_add_func ("/expr/boundingbox", test_boundingbox);
	g_test_add_func ("/expr/relocate", test_relocate);
	g_test_add_func ("/expr/sharer", test_sharer);
}

int
main (int argc, char **argv)
{
	GOErrorInfo *errs = NULL;
	int res;
	GOCmdContext *ctxt;

	argv = (char **) gnm_pre_parse_init (argc, (char const **) argv);
	gnm_conf_set_persistence (FALSE);
	gnm_init ();

	g_test_init (&argc, &argv, NULL);

	ctxt = GO_CMD_CONTEXT (gnm_cmd_context_stderr_new ());
	gnm_plugins_init (ctxt);
	go_plugin_db_activate_plugin_list (go_plugins_get_available_plugins (),
					   &errs);
	if (errs != NULL)
		go_error_info_free (errs);

	register_expr_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
