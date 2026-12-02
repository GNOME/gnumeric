/*
 * test-value.c: Tests for the Gnumeric value API.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /value/.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <value.h>
#include <parse-util.h>
#include <position.h>
#include <workbook.h>
#include <sheet.h>
#include <ranges.h>
#include <numbers.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	GnmParsePos pp;
} ValueFixture;

static ValueFixture *
fixture_new (void)
{
	ValueFixture *f = g_new0 (ValueFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	parse_pos_init (&f->pp, f->wb, f->sheet, 0, 0);

	return f;
}

static void
fixture_free (ValueFixture *f)
{
	g_object_unref (f->wb);
	g_free (f);
}

// Conventions with deterministic output for booleans and errors.
static GnmConventions *
plain_conventions (void)
{
	GnmConventions *convs = gnm_conventions_new ();

	convs->output.translated = FALSE;
	convs->array_col_sep = ',';
	convs->array_row_sep = ';';

	return convs;
}

static char *
value_text (GnmValue const *v, GnmConventions const *convs)
{
	GString *s = g_string_new (NULL);

	value_get_as_gstring (v, s, convs);
	return g_string_free (s, FALSE);
}

static void
assert_value_text (GnmValue const *v, GnmConventions const *convs,
		   char const *expected)
{
	char *text = value_text (v, convs);

	if (strcmp (text, expected) != 0)
		g_test_message ("value printed as \"%s\", expected \"%s\".",
				text, expected);
	g_assert_cmpstr (text, ==, expected);
	g_free (text);
}

// -------------------------------------------------------------------------

static void
test_empty (void)
{
	GnmValue *v = value_new_empty ();
	gboolean err;
	char *text;

	g_assert_cmpint (v->v_any.type, ==, VALUE_EMPTY);
	g_assert (VALUE_IS_EMPTY (v));
	g_assert (VALUE_IS_EMPTY_OR_ERROR (v));
	g_assert (!VALUE_IS_STRING (v));
	g_assert (!VALUE_IS_NUMBER (v));
	g_assert_cmpint (value_type_of (v), ==, VALUE_EMPTY);
	g_assert_cmpint (value_get_as_int (v), ==, 0);
	g_assert_cmpfloat (value_get_as_float (v), ==, 0);
	g_assert (value_is_zero (v));
	g_assert (!value_get_as_bool (v, &err));
	g_assert (!err);
	g_assert (!value_get_as_bool (NULL, &err));
	g_assert (!err);
	g_assert (value_equal (v, value_new_empty ()));
	g_assert_cmpuint (value_hash (v), ==, value_hash (value_new_empty ()));

	text = value_get_as_string (v);
	g_assert_cmpstr (text, ==, "");
	g_free (text);

	// Empty is its own singleton; releasing it is a no-op.
	value_release (v);
	value_release (NULL);
}

static void
test_boolean (void)
{
	GnmConventions *convs = plain_conventions ();
	GnmValue *t = value_new_bool (TRUE);
	GnmValue *f = value_new_bool (FALSE);
	gboolean err;

	g_assert_cmpint (t->v_any.type, ==, VALUE_BOOLEAN);
	g_assert (VALUE_IS_BOOLEAN (t));
	g_assert (VALUE_IS_NUMBER (t));
	g_assert (!VALUE_IS_FLOAT (t));
	g_assert_cmpint (value_type_of (t), ==, VALUE_BOOLEAN);

	g_assert (value_get_as_bool (t, &err));
	g_assert (!err);
	g_assert (!value_get_as_bool (f, &err));
	g_assert (!err);
	g_assert (value_get_as_checked_bool (t));
	g_assert (!value_get_as_checked_bool (f));

	g_assert_cmpint (value_get_as_int (t), ==, 1);
	g_assert_cmpint (value_get_as_int (f), ==, 0);
	g_assert_cmpfloat (value_get_as_float (t), ==, 1);
	g_assert_cmpfloat (value_get_as_float (f), ==, 0);
	g_assert (!value_is_zero (t));
	g_assert (value_is_zero (f));

	g_assert (value_equal (t, value_new_bool (TRUE)));
	g_assert (!value_equal (t, f));
	g_assert_cmpuint (value_hash (t), ==, value_hash (value_new_bool (TRUE)));

	assert_value_text (t, convs, "TRUE");
	assert_value_text (f, convs, "FALSE");

	g_assert (value_compare (t, f, TRUE) == IS_GREATER);
	g_assert (value_compare (f, t, TRUE) == IS_LESS);

	value_release (t);
	value_release (f);
	g_object_unref (convs);
}

static void
test_float (void)
{
	GnmConventions *convs = plain_conventions ();
	GnmValue *v = value_new_float (1.5);
	GnmValue *same = value_new_float (1.5);
	GnmValue *neg = value_new_float (-2.75);
	GnmValue *zero = value_new_float (0.0);
	GnmValue *negzero = value_new_float (-0.0);
	GnmValue *tiny = value_new_float (1e-20);
	GnmValue *small = value_new_float (1e-10);
	GnmValue *big = value_new_float (1e30);
	GnmValue *nbig = value_new_float (-1e30);
	GnmValue *iv = value_new_int (7);
	GnmValue *inf, *nan;
	volatile gnm_float huge = GNM_MAX;
	gboolean err;

	g_assert_cmpint (v->v_any.type, ==, VALUE_FLOAT);
	g_assert (VALUE_IS_FLOAT (v));
	g_assert (VALUE_IS_NUMBER (v));
	g_assert (!VALUE_IS_BOOLEAN (v));
	g_assert_cmpint (value_type_of (v), ==, VALUE_FLOAT);
	g_assert_cmpfloat (value_get_as_float (v), ==, 1.5);
	g_assert_cmpint (value_get_as_int (v), ==, 1);
	g_assert_cmpint (value_get_as_int (neg), ==, -2);
	g_assert (value_get_as_bool (v, &err));
	g_assert (!err);
	g_assert (!value_get_as_bool (zero, &err));
	g_assert (!err);
	g_assert (!value_is_zero (v));
	g_assert (value_is_zero (zero));
	g_assert (value_is_zero (negzero));
	g_assert_cmpfloat (value_get_as_float (negzero), ==, 0);
	g_assert (value_is_zero (tiny));
	g_assert (!value_is_zero (small));

	// Out-of-range integers are clamped.
	g_assert_cmpint (value_get_as_int (big), ==, G_MAXINT);
	g_assert_cmpint (value_get_as_int (nbig), ==, G_MININT);

	// Non-finite values become #NUM!.
	inf = value_new_float (huge * 2);
	nan = value_new_float (gnm_nan);
	g_assert (VALUE_IS_ERROR (inf));
	g_assert_cmpint (value_error_classify (inf), ==, GNM_ERROR_NUM);
	g_assert (VALUE_IS_ERROR (nan));
	g_assert_cmpint (value_error_classify (nan), ==, GNM_ERROR_NUM);

	g_assert (value_equal (v, same));
	g_assert (!value_equal (v, zero));
	g_assert_cmpuint (value_hash (v), ==, value_hash (same));

	assert_value_text (v, convs, "1.5");
	assert_value_text (iv, convs, "7");
	g_assert_cmpint (iv->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat (value_get_as_float (iv), ==, 7);

	g_assert (value_compare (v, same, TRUE) == IS_EQUAL);
	g_assert (value_compare (v, zero, TRUE) == IS_GREATER);
	g_assert (value_compare (zero, v, TRUE) == IS_LESS);

	value_release (v);
	value_release (same);
	value_release (neg);
	value_release (zero);
	value_release (negzero);
	value_release (tiny);
	value_release (small);
	value_release (big);
	value_release (nbig);
	value_release (iv);
	value_release (inf);
	value_release (nan);
	g_object_unref (convs);
}

static void
test_string (void)
{
	GnmConventions *convs = plain_conventions ();
	GnmValue *v = value_new_string ("abc");
	GnmValue *nocopy = value_new_string_nocopy (g_strdup ("xyz"));
	GnmValue *gostr = value_new_string_str (go_string_new ("q"));
	GnmValue *uni = value_new_string ("\xc3\xa6\xc3\xb8\xc3\xa5");
	GnmValue *number = value_new_string ("1.25");
	GnmValue *mixed = value_new_string ("42abc");
	GnmValue *dup;
	GnmValue *t, *f, *junk;
	gboolean err;

	g_assert_cmpint (v->v_any.type, ==, VALUE_STRING);
	g_assert (VALUE_IS_STRING (v));
	g_assert_cmpint (value_type_of (v), ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (v), ==, "abc");
	assert_value_text (v, convs, "abc");

	// Other conversions read what they can from the text.
	g_assert_cmpfloat (value_get_as_float (v), ==, 0);
	g_assert_cmpint (value_get_as_int (v), ==, 0);
	g_assert_cmpfloat (value_get_as_float (number), ==, 1.25);
	g_assert_cmpint (value_get_as_int (mixed), ==, 42);

	// Text that reads as a non-finite number gives a finite result.
	{
		static char const *const texts[] = {
			"inf", "+inf", "-inf", "infinity", "nan", "-nan",
			"1e999", "-1e999"
		};
		unsigned i;

		for (i = 0; i < G_N_ELEMENTS (texts); i++) {
			GnmValue *s = value_new_string (texts[i]);
			gnm_float f = value_get_as_float (s);

			g_assert (gnm_finite (f));
			g_assert_cmpfloat (f, ==, 0);
			value_release (s);
		}
	}

	t = value_new_string ("TRUE");
	f = value_new_string ("FALSE");
	junk = value_new_string ("maybe");
	g_assert (value_get_as_bool (t, &err));
	g_assert (!err);
	g_assert (!value_get_as_bool (f, &err));
	g_assert (!err);
	g_assert (!value_get_as_bool (junk, &err));
	g_assert (err);
	g_assert (value_get_as_checked_bool (t));

	g_assert_cmpstr (value_peek_string (nocopy), ==, "xyz");
	g_assert_cmpstr (value_peek_string (gostr), ==, "q");
	g_assert_cmpstr (value_peek_string (uni), ==, "\xc3\xa6\xc3\xb8\xc3\xa5");
	assert_value_text (uni, convs, "\xc3\xa6\xc3\xb8\xc3\xa5");

	{
		GnmValue *same = value_new_string ("abc");

		g_assert (value_equal (v, same));
		g_assert_cmpuint (value_hash (v), ==, value_hash (same));
		value_release (same);
	}
	g_assert (!value_equal (v, number));

	// Duplicates stay valid when the original goes away.
	dup = value_dup (v);
	value_release (v);
	g_assert_cmpstr (value_peek_string (dup), ==, "abc");
	value_release (dup);

	value_release (nocopy);
	value_release (gostr);
	value_release (uni);
	value_release (number);
	value_release (mixed);
	value_release (t);
	value_release (f);
	value_release (junk);
	g_object_unref (convs);
}

static void
test_error (void)
{
	GnmConventions *convs = plain_conventions ();
	GnmValue *div0 = value_new_error_std (NULL, GNM_ERROR_DIV0);
	GnmValue *div0b = value_new_error_std (NULL, GNM_ERROR_DIV0);
	GnmValue *na = value_new_error_std (NULL, GNM_ERROR_NA);
	GnmValue *custom = value_new_error (NULL, "oops");
	GnmValue *from;
	gboolean err;

	g_assert_cmpint (div0->v_any.type, ==, VALUE_ERROR);
	g_assert (VALUE_IS_ERROR (div0));
	g_assert (VALUE_IS_EMPTY_OR_ERROR (div0));
	g_assert_cmpint (value_type_of (div0), ==, VALUE_ERROR);
	g_assert_cmpint (value_error_classify (div0), ==, GNM_ERROR_DIV0);
	g_assert_cmpint (value_error_classify (na), ==, GNM_ERROR_NA);

	g_assert_cmpstr (value_error_name (GNM_ERROR_NULL, FALSE), ==, "#NULL!");
	g_assert_cmpstr (value_error_name (GNM_ERROR_DIV0, FALSE), ==, "#DIV/0!");
	g_assert_cmpstr (value_error_name (GNM_ERROR_VALUE, FALSE), ==, "#VALUE!");
	g_assert_cmpstr (value_error_name (GNM_ERROR_REF, FALSE), ==, "#REF!");
	g_assert_cmpstr (value_error_name (GNM_ERROR_NAME, FALSE), ==, "#NAME?");
	g_assert_cmpstr (value_error_name (GNM_ERROR_NUM, FALSE), ==, "#NUM!");
	g_assert_cmpstr (value_error_name (GNM_ERROR_NA, FALSE), ==, "#N/A");

	assert_value_text (div0, convs, "#DIV/0!");
	assert_value_text (na, convs, "#N/A");
	assert_value_text (custom, convs, "#\"oops\"");
	g_assert_cmpint (value_error_classify (custom), ==, GNM_ERROR_UNKNOWN);

	g_assert (!value_get_as_bool (div0, &err));
	g_assert (err);
	g_assert_cmpint (value_get_as_int (div0), ==, 0);
	g_assert_cmpfloat (value_get_as_float (div0), ==, 0);
	g_assert (value_is_zero (div0));

	g_assert (value_equal (div0, div0b));
	g_assert (!value_equal (div0, na));
	g_assert_cmpuint (value_hash (div0), ==, value_hash (div0b));

	// Errors sort above everything else.
	g_assert (value_compare (div0, na, TRUE) != TYPE_MISMATCH);

	from = value_new_from_string (VALUE_ERROR, "#DIV/0!", NULL, FALSE);
	g_assert_nonnull (from);
	g_assert_cmpint (value_error_classify (from), ==, GNM_ERROR_DIV0);
	value_release (from);

	from = value_new_from_string (VALUE_ERROR, "#oops", NULL, FALSE);
	g_assert_nonnull (from);
	g_assert_cmpint (value_error_classify (from), ==, GNM_ERROR_UNKNOWN);
	value_release (from);

	value_release (div0);
	value_release (div0b);
	value_release (na);
	value_release (custom);
	g_object_unref (convs);
}

static void
test_from_string (void)
{
	GnmValue *v;

	v = value_new_from_string (VALUE_FLOAT, "1.5", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert_cmpfloat (value_get_as_float (v), ==, 1.5);
	value_release (v);

	v = value_new_from_string (VALUE_FLOAT, "1e3", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert_cmpfloat (value_get_as_float (v), ==, 1000);
	value_release (v);

	// The old VALUE_INTEGER spelling is read as a float.
	v = value_new_from_string (VALUE_INTEGER, "42", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert_cmpint (v->v_any.type, ==, VALUE_FLOAT);
	g_assert_cmpfloat (value_get_as_float (v), ==, 42);
	value_release (v);

	g_assert_null (value_new_from_string (VALUE_FLOAT, "abc", NULL, FALSE));
	g_assert_null (value_new_from_string (VALUE_FLOAT, "", NULL, FALSE));

	v = value_new_from_string (VALUE_BOOLEAN, "true", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert (value_get_as_checked_bool (v));
	value_release (v);

	v = value_new_from_string (VALUE_BOOLEAN, "FALSE", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert (!value_get_as_checked_bool (v));
	value_release (v);

	// Only TRUE and FALSE are booleans.
	g_assert_null (value_new_from_string (VALUE_BOOLEAN, "yes", NULL, FALSE));

	v = value_new_from_string (VALUE_STRING, "hello", NULL, FALSE);
	g_assert_nonnull (v);
	g_assert_cmpint (v->v_any.type, ==, VALUE_STRING);
	g_assert_cmpstr (value_peek_string (v), ==, "hello");
	value_release (v);

	v = value_new_from_string (VALUE_EMPTY, "whatever", NULL, FALSE);
	g_assert (VALUE_IS_EMPTY (v));
	value_release (v);

	// A value format is dropped for empty and boolean values, which
	// cannot carry one.
	{
		GOFormat *fmt = go_format_new_from_XL ("0.00");

		v = value_new_from_string (VALUE_EMPTY, "", fmt, FALSE);
		g_assert_nonnull (v);
		g_assert (VALUE_IS_EMPTY (v));
		g_assert_null (VALUE_FMT (v));
		value_release (v);

		v = value_new_from_string (VALUE_BOOLEAN, "TRUE", fmt, FALSE);
		g_assert_nonnull (v);
		g_assert (VALUE_IS_BOOLEAN (v));
		g_assert_null (VALUE_FMT (v));
		value_release (v);

		v = value_new_from_string (VALUE_FLOAT, "1.5", fmt, FALSE);
		g_assert_nonnull (v);
		g_assert (VALUE_FMT (v) == fmt);
		value_release (v);

		go_format_unref (fmt);
	}

	// Array and range values cannot be read from text this way.
	g_assert_null (value_new_from_string (VALUE_ARRAY, "x", NULL, FALSE));
	g_assert_null (value_new_from_string (VALUE_CELLRANGE, "A1:B2", NULL, FALSE));
}

static void
test_compare (void)
{
	GnmValue *one = value_new_float (1);
	GnmValue *two = value_new_float (2);
	GnmValue *zero = value_new_float (0);
	GnmValue *t = value_new_bool (TRUE);
	GnmValue *f = value_new_bool (FALSE);
	GnmValue *empty = value_new_empty ();
	GnmValue *estr = value_new_string ("");
	GnmValue *str = value_new_string ("x");
	GnmValue *upper = value_new_string ("A");
	GnmValue *lower = value_new_string ("a");
	GnmValue *err = value_new_error_std (NULL, GNM_ERROR_NA);
	GnmValue *arr = value_new_array_empty (1, 1);

	g_assert (value_compare (one, one, TRUE) == IS_EQUAL);
	g_assert (value_compare (zero, empty, TRUE) == IS_EQUAL);
	g_assert (value_compare (one, two, TRUE) == IS_LESS);
	g_assert (value_compare (two, one, TRUE) == IS_GREATER);
	g_assert (value_compare_no_cache (one, two, TRUE) == IS_LESS);
	g_assert (value_compare_no_cache (two, one, TRUE) == IS_GREATER);

	// Blank counts as 0 and FALSE.
	g_assert (value_compare (one, empty, TRUE) == IS_GREATER);
	g_assert (value_compare (f, empty, TRUE) == IS_EQUAL);
	g_assert (value_compare (t, empty, TRUE) == IS_GREATER);

	// Number < boolean < string < error.
	g_assert (value_compare (one, t, TRUE) == IS_LESS);
	g_assert (value_compare (str, one, TRUE) == IS_GREATER);
	g_assert (value_compare (str, t, TRUE) == IS_LESS);
	g_assert (value_compare (str, err, TRUE) == IS_LESS);
	g_assert (value_compare (err, str, TRUE) == IS_GREATER);
	g_assert (value_compare (err, one, TRUE) == IS_GREATER);
	g_assert (value_compare (err, empty, TRUE) == IS_GREATER);

	// Blank is the empty string, but not the string "x".
	g_assert (value_compare (empty, estr, TRUE) == IS_EQUAL);
	g_assert (value_compare (empty, str, TRUE) == IS_LESS);

	// Case sensitivity.
	g_assert (value_compare (upper, lower, TRUE) != IS_EQUAL);
	g_assert (value_compare (upper, lower, FALSE) == IS_EQUAL);

	// Compound values do not compare.
	g_assert (value_compare (arr, one, TRUE) == TYPE_MISMATCH);

	// qsort style comparisons.
	{
		GnmValue const *vals[2] = { one, two };

		g_assert_cmpint (value_cmp (&vals[0], &vals[1]), <, 0);
		g_assert_cmpint (value_cmp_reverse (&vals[0], &vals[1]), >, 0);
	}

	value_release (one);
	value_release (two);
	value_release (zero);
	value_release (t);
	value_release (f);
	value_release (empty);
	value_release (estr);
	value_release (str);
	value_release (upper);
	value_release (lower);
	value_release (err);
	value_release (arr);
}

static void
test_array (void)
{
	GnmConventions *convs = plain_conventions ();
	GnmValue *empty = value_new_array_empty (2, 3);
	GnmValue *filled = value_new_array_empty (2, 2);
	GnmValue *zeros = value_new_array (2, 2);
	GnmValue *dup;
	GnmValue *slice;
	GnmValue *other;
	gboolean err;

	g_assert_cmpint (empty->v_any.type, ==, VALUE_ARRAY);
	g_assert (VALUE_IS_ARRAY (empty));
	g_assert_cmpint (value_type_of (empty), ==, VALUE_ARRAY);
	g_assert_cmpint (empty->v_array.x, ==, 2);
	g_assert_cmpint (empty->v_array.y, ==, 3);
	g_assert_cmpint (value_area_get_width (empty, NULL), ==, 2);
	g_assert_cmpint (value_area_get_height (empty, NULL), ==, 3);

	// Fresh empty arrays contain empty values; fetching yields the
	// value_zero singleton.
	g_assert (VALUE_IS_EMPTY (value_area_get_x_y (empty, 1, 2, NULL)));
	g_assert (value_area_fetch_x_y (empty, 1, 2, NULL) == value_zero);

	// Arrays are not numbers or booleans.
	g_assert_cmpint (value_get_as_int (empty), ==, 0);
	g_assert_cmpfloat (value_get_as_float (empty), ==, 0);
	g_assert (!value_get_as_bool (empty, &err));
	g_assert (err);

	value_array_set (filled, 0, 0, value_new_float (1));
	value_array_set (filled, 1, 0, value_new_float (2));
	value_array_set (filled, 0, 1, value_new_float (3));
	value_array_set (filled, 1, 1, value_new_float (4));
	assert_value_text (filled, convs, "{1,2;3,4}");
	g_assert_cmpfloat
		(value_get_as_float (value_area_get_x_y (filled, 1, 0, NULL)),
		 ==, 2);
	g_assert_cmpfloat
		(value_get_as_float (value_area_get_x_y (filled, 0, 1, NULL)),
		 ==, 3);

	// value_new_array starts out as zeros.
	g_assert (VALUE_IS_FLOAT (value_area_get_x_y (zeros, 0, 0, NULL)));
	g_assert_cmpfloat
		(value_get_as_float (value_area_get_x_y (zeros, 1, 1, NULL)),
		 ==, 0);
	assert_value_text (zeros, convs, "{0,0;0,0}");

	// Duplicates are deep copies.
	dup = value_dup (zeros);
	g_assert (value_equal (zeros, dup));
	g_assert_cmpuint (value_hash (zeros), ==, value_hash (dup));
	value_array_set (dup, 0, 0, value_new_float (9));
	g_assert (!value_equal (zeros, dup));
	value_release (dup);

	// Slices.
	slice = value_area_slice (zeros, 0, 0, 1, 1, NULL);
	g_assert (value_equal (slice, zeros));
	value_release (slice);

	slice = value_area_slice (filled, 1, 1, 1, 1, NULL);
	g_assert_cmpint (value_area_get_width (slice, NULL), ==, 1);
	g_assert_cmpint (value_area_get_height (slice, NULL), ==, 1);
	g_assert_cmpfloat
		(value_get_as_float (value_area_get_x_y (slice, 0, 0, NULL)),
		 ==, 4);
	value_release (slice);

	// Different sizes are not equal.
	other = value_new_array_empty (3, 2);
	g_assert (!value_equal (zeros, other));
	value_release (other);

	value_release (empty);
	value_release (filled);
	value_release (zeros);
	g_object_unref (convs);
}

static void
test_cellrange (void)
{
	ValueFixture *f = fixture_new ();
	GnmEvalPos ep;
	GnmRange range;
	GnmValue *v;
	GnmValue *v2;
	GnmRangeRef const *rr;

	eval_pos_init_sheet (&ep, f->sheet);

	// A range built from coordinates is absolute.
	range_init (&range, 0, 0, 1, 1);
	v = value_new_cellrange_r (f->sheet, &range);
	g_assert_cmpint (v->v_any.type, ==, VALUE_CELLRANGE);
	g_assert (VALUE_IS_CELLRANGE (v));
	g_assert_cmpint (value_type_of (v), ==, VALUE_CELLRANGE);
	rr = value_get_rangeref (v);
	g_assert_nonnull (rr);
	g_assert (rr->a.sheet == f->sheet);
	g_assert (rr->b.sheet == f->sheet);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert_cmpint (rr->b.row, ==, 1);
	g_assert (!rr->a.col_relative && !rr->a.row_relative);
	g_assert (!rr->b.col_relative && !rr->b.row_relative);

	g_assert_cmpint (value_area_get_width (v, &ep), ==, 2);
	g_assert_cmpint (value_area_get_height (v, &ep), ==, 2);

	// An equivalent range value compares and hashes equally.
	v2 = value_new_cellrange_unsafe (&rr->a, &rr->b);
	g_assert (value_equal (v, v2));
	g_assert_cmpuint (value_hash (v), ==, value_hash (v2));
	value_release (v2);

	// Textual ranges may be relative, and pick up the sheet.  The end
	// sheet is left NULL, meaning "same as the start".
	v2 = value_new_cellrange_str (f->sheet, "A1:B2");
	g_assert_nonnull (v2);
	rr = value_get_rangeref (v2);
	g_assert (rr->a.sheet == f->sheet);
	g_assert_null (rr->b.sheet);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert (rr->a.col_relative);
	g_assert (rr->a.row_relative);
	g_assert_cmpint (value_area_get_width (v2, &ep), ==, 2);
	value_release (v2);

	v2 = value_new_cellrange_str (f->sheet, "Sheet1!A1:B2");
	g_assert_nonnull (v2);
	g_assert (!value_equal (v, v2));	// relative vs absolute
	rr = value_get_rangeref (v2);
	g_assert (rr->a.sheet == f->sheet);
	g_assert_null (rr->b.sheet);
	g_assert (rr->a.col_relative);
	value_release (v2);

	g_assert_null (value_new_cellrange_str (f->sheet, "NoSuch!A1"));
	g_assert_null (value_new_cellrange_str (f->sheet, "garbage"));

	// Parsing relative to a position stores offsets from it.
	v2 = value_new_cellrange_parsepos_str (&f->pp, "A1:B2", 0);
	g_assert_nonnull (v2);
	rr = value_get_rangeref (v2);
	g_assert_null (rr->a.sheet);
	g_assert_null (rr->b.sheet);
	g_assert_cmpint (rr->a.col, ==, 0);
	g_assert_cmpint (rr->a.row, ==, 0);
	g_assert_cmpint (rr->b.col, ==, 1);
	g_assert_cmpint (rr->b.row, ==, 1);
	g_assert (rr->a.col_relative && rr->a.row_relative);
	g_assert (rr->b.col_relative && rr->b.row_relative);
	value_release (v2);

	// Inverted corners are normalized by the area functions.
	{
		GnmRangeRef inv;
		GnmValue *invv;

		inv.a.sheet = inv.b.sheet = f->sheet;
		inv.a.col = 1;
		inv.a.row = 4;
		inv.b.col = 0;
		inv.b.row = 0;
		inv.a.col_relative = inv.a.row_relative = FALSE;
		inv.b.col_relative = inv.b.row_relative = FALSE;
		invv = value_new_cellrange_unsafe (&inv.a, &inv.b);
		g_assert_cmpint (value_area_get_width (invv, &ep), ==, 2);
		g_assert_cmpint (value_area_get_height (invv, &ep), ==, 5);
		value_release (invv);
	}

	value_release (v);
	fixture_free (f);
}

static void
test_coerce (void)
{
	ValueFixture *f = fixture_new ();
	GnmEvalPos ep;
	GnmValue *v;
	gboolean valid;

	eval_pos_init_sheet (&ep, f->sheet);

	v = value_coerce_to_number (value_new_string ("12.5"), &valid, &ep);
	g_assert (valid);
	g_assert_cmpfloat (value_get_as_float (v), ==, 12.5);
	value_release (v);

	v = value_coerce_to_number (value_new_string ("abc"), &valid, &ep);
	g_assert (!valid);
	g_assert (VALUE_IS_ERROR (v));
	g_assert_cmpint (value_error_classify (v), ==, GNM_ERROR_VALUE);
	value_release (v);

	v = value_coerce_to_number (value_new_bool (TRUE), &valid, &ep);
	g_assert (valid);
	g_assert_cmpfloat (value_get_as_float (v), ==, 1);
	value_release (v);

	v = value_coerce_to_number (value_new_empty (), &valid, &ep);
	g_assert (!valid);
	g_assert (VALUE_IS_ERROR (v));
	value_release (v);

	v = value_coerce_to_number (value_new_error_std (NULL, GNM_ERROR_NA),
				    &valid, &ep);
	g_assert (!valid);
	g_assert_cmpint (value_error_classify (v), ==, GNM_ERROR_NA);
	value_release (v);

	fixture_free (f);
}

static void
test_string_args (void)
{
	GnmValue *v;

	value_string_arg_push_marker ();

	v = value_new_string ("abc");
	g_assert_cmpstr (value_string_arg (v), ==, "abc");
	value_release (v);

	v = value_new_float (2);
	g_assert_cmpstr (value_string_arg (v), ==, "2");
	value_release (v);

	v = value_new_error (NULL, "oops");
	g_assert_cmpstr (value_string_arg (v), ==, "oops");
	value_release (v);

	value_string_arg_pop_to_marker ();
}

// -------------------------------------------------------------------------

static void
register_value_tests (void)
{
	g_test_add_func ("/value/empty", test_empty);
	g_test_add_func ("/value/boolean", test_boolean);
	g_test_add_func ("/value/float", test_float);
	g_test_add_func ("/value/string", test_string);
	g_test_add_func ("/value/error", test_error);
	g_test_add_func ("/value/from-string", test_from_string);
	g_test_add_func ("/value/compare", test_compare);
	g_test_add_func ("/value/array", test_array);
	g_test_add_func ("/value/cellrange", test_cellrange);
	g_test_add_func ("/value/coerce", test_coerce);
	g_test_add_func ("/value/string-args", test_string_args);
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

	register_value_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
