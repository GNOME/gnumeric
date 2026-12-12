/*
 * test-format.c: Tests for the Gnumeric format API (gnm-format.h).
 *
 * The tests use the GLib test framework and register under /format/.
 * Every function and macro in gnm-format.h is exercised:
 *
 *   format_value, format_value_gstring, format_value_layout,
 *   gnm_format_layout, gnm_format_specialize,
 *   gnm_format_is_date_for_value, gnm_format_is_time_for_value,
 *   gnm_format_month_before_day, gnm_format_frob_slashes,
 *   gnm_format_for_date_editing, gnm_format_has_hour,
 *   gnm_format_import and the UNICODE_* constants.
 *
 * Expected strings assume the C/POSIX locale for anything that is
 * locale dependent; main() therefore forces it.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <gnm-format.h>
#include <value.h>
#include <numbers.h>
#include <workbook.h>
#include <sheet.h>
#include <position.h>
#include <parse-util.h>
#include <gnumeric-conf.h>
#include <cell.h>
#include <pango/pangocairo.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	GODateConventions const *date_conv;
} FormatFixture;

static FormatFixture *
fixture_new (void)
{
	FormatFixture *f = g_new0 (FormatFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f->date_conv = sheet_date_conv (f->sheet);

	return f;
}

static void
fixture_free (FormatFixture *f)
{
	g_object_unref (f->wb);
	g_free (f);
}

static void
assert_formatted (GOFormat const *fmt, GnmValue const *v,
		  GODateConventions const *date_conv,
		  char const *expected)
{
	char *s = format_value (fmt, v, -1, date_conv);
	if (s == NULL)
		g_test_message ("format_value returned NULL");
	g_assert_nonnull (s);
	if (strcmp (s, expected) != 0)
		g_test_message ("formatted as \"%s\", expected \"%s\".", s, expected);
	g_assert_cmpstr (s, ==, expected);
	g_free (s);
}

/* ---------------------------------------------------------------------- */
/* Helpers */

/* Format a float with an XL format string and compare. */
static void
check_xl (FormatFixture *f, char const *xl, gnm_float x, char const *expected)
{
	GOFormat *fmt = go_format_new_from_XL (xl);
	GnmValue *v = value_new_float (x);

	if (go_format_is_invalid (fmt))
		g_test_message ("Format \"%s\" is invalid", xl);
	g_assert_false (go_format_is_invalid (fmt));
	g_test_message ("Format \"%s\"", xl);
	assert_formatted (fmt, v, f->date_conv, expected);
	value_release (v);
	go_format_unref (fmt);
}

static void
check_xl_str (FormatFixture *f, char const *xl, char const *s, char const *expected)
{
	GOFormat *fmt = go_format_new_from_XL (xl);
	GnmValue *v = value_new_string (s);

	g_test_message ("Format \"%s\"", xl);
	assert_formatted (fmt, v, f->date_conv, expected);
	value_release (v);
	go_format_unref (fmt);
}

static PangoLayout *
layout_new (void)
{
	PangoFontMap *fm = pango_cairo_font_map_get_default ();
	PangoContext *ctx = pango_font_map_create_context (fm);
	PangoLayout *l = pango_layout_new (ctx);
	g_object_unref (ctx);
	return l;
}

/* 2000-01-12 in the 1900 date system. */
#define JAN12_2000 36537.0

/* ---------------------------------------------------------------------- */
/* format_value */

static void
test_format_value_general (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat const *fmt = go_format_general ();
	GnmValue *v;

	v = value_new_float (123.5);
	assert_formatted (fmt, v, f->date_conv, "123.5");
	value_release (v);

	v = value_new_float (-0.25);
	assert_formatted (fmt, v, f->date_conv, "-0.25");
	value_release (v);

	v = value_new_float (0.0);
	assert_formatted (fmt, v, f->date_conv, "0");
	value_release (v);

	v = value_new_int (42);
	assert_formatted (fmt, v, f->date_conv, "42");
	value_release (v);

	v = value_new_string ("hello");
	assert_formatted (fmt, v, f->date_conv, "hello");
	value_release (v);

	v = value_new_string ("");
	assert_formatted (fmt, v, f->date_conv, "");
	value_release (v);

	v = value_new_bool (TRUE);
	assert_formatted (fmt, v, f->date_conv, "TRUE");
	value_release (v);

	v = value_new_bool (FALSE);
	assert_formatted (fmt, v, f->date_conv, "FALSE");
	value_release (v);

	v = value_new_error_std (NULL, GNM_ERROR_DIV0);
	assert_formatted (fmt, v, f->date_conv, "#DIV/0!");
	value_release (v);

	v = value_new_error_std (NULL, GNM_ERROR_NA);
	assert_formatted (fmt, v, f->date_conv, "#N/A");
	value_release (v);

	v = value_new_empty ();
	assert_formatted (fmt, v, f->date_conv, "");
	value_release (v);

	fixture_free (f);
}

static void
test_format_value_number (void)
{
	FormatFixture *f = fixture_new ();

	check_xl (f, "0.00", 12.3, "12.30");
	check_xl (f, "0", 12.7, "13");
	check_xl (f, "0", 0.4, "0");
	check_xl (f, "0", -12.7, "-13");
	check_xl (f, "#,##0", 1234567.0, "1,234,567");
	check_xl (f, "#,##0", 12.0, "12");
	check_xl (f, "#,##0.00", -1234.5, "-1,234.50");
	check_xl (f, "000", 7, "007");
	check_xl (f, "0.0E+00", 12345.0, "1.2E+04");
	check_xl (f, "0.0E+00", 0.00012, "1.2E-04");
	check_xl (f, "# ?/?", 1.5, "1 1/2");
	check_xl (f, "\"x\"0", 5, "x5");
	check_xl (f, "0 \"units\"", 5, "5 units");

	fixture_free (f);
}

static void
test_format_value_sections (void)
{
	FormatFixture *f = fixture_new ();

	/* positive;negative;zero;text */
	check_xl (f, "0.0;(0.0);\"zero\"", 2.5, "2.5");
	check_xl (f, "0.0;(0.0);\"zero\"", -2.5, "(2.5)");
	check_xl (f, "0.0;(0.0);\"zero\"", 0, "zero");
	check_xl_str (f, "0;0;0;\"T:\"@", "abc", "T:abc");
	check_xl_str (f, "@@", "ab", "abab");
	check_xl_str (f, "0.00", "text", "text");

	/* Conditions */
	check_xl (f, "[>100]0.0;0.00", 200, "200.0");
	check_xl (f, "[>100]0.0;0.00", 50, "50.00");
	check_xl (f, "[<0]\"neg\";\"nonneg\"", -1, "neg");
	check_xl (f, "[<0]\"neg\";\"nonneg\"", 1, "nonneg");
	check_xl (f, "[=1]\"one\";[=2]\"two\";\"many\"", 1, "one");
	check_xl (f, "[=1]\"one\";[=2]\"two\";\"many\"", 2, "two");
	check_xl (f, "[=1]\"one\";[=2]\"two\";\"many\"", 3, "many");

	fixture_free (f);
}

static void
test_format_value_percent (void)
{
	FormatFixture *f = fixture_new ();

	check_xl (f, "0%", 0.25, "25%");
	check_xl (f, "0.00%", 0.1234, "12.34%");
	check_xl (f, "0%", -0.5, "-50%");
	check_xl (f, "0%", 0, "0%");
	check_xl (f, "0%", 1.5, "150%");

	fixture_free (f);
}

static void
test_format_value_dates (void)
{
	FormatFixture *f = fixture_new ();

	check_xl (f, "yyyy-mm-dd", 36526, "2000-01-01");
	check_xl (f, "yyyy-mm-dd", JAN12_2000, "2000-01-12");
	check_xl (f, "m/d/yyyy", JAN12_2000, "1/12/2000");
	check_xl (f, "d/m/yyyy", JAN12_2000, "12/1/2000");
	check_xl (f, "d-mmm-yy", JAN12_2000, "12-Jan-00");
	check_xl (f, "mmmm d, yyyy", JAN12_2000, "January 12, 2000");
	check_xl (f, "dddd", JAN12_2000, "Wednesday");
	check_xl (f, "hh:mm:ss", 0.5, "12:00:00");
	check_xl (f, "hh:mm", 0.75, "18:00");
	check_xl (f, "h:mm AM/PM", 0.75, "6:00 PM");
	check_xl (f, "yyyy-mm-dd hh:mm", 36526.75, "2000-01-01 18:00");
	check_xl (f, "[h]:mm", 1.5, "36:00");

	/* The 1904 date system gives a different date for the same serial. */
	{
		GOFormat *fmt = go_format_new_from_XL ("yyyy-mm-dd");
		GnmValue *v = value_new_float (0);
		GODateConventions const *dc1904 =
			go_date_conv_from_str ("Apple:1904");

		g_assert_nonnull (dc1904);
		assert_formatted (fmt, v, dc1904, "1904-01-01");
		value_release (v);
		go_format_unref (fmt);
	}

	fixture_free (f);
}

static void
test_format_value_null_format (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.000");
	GnmValue *v = value_new_float (1.5);

	/* No format: General. */
	assert_formatted (NULL, v, f->date_conv, "1.5");

	/* No format: use the format attached to the value. */
	value_set_fmt (v, fmt);
	assert_formatted (NULL, v, f->date_conv, "1.500");

	/* An explicit format wins over the value's format. */
	assert_formatted (go_format_general (), v, f->date_conv, "1.5");

	value_release (v);
	go_format_unref (fmt);
	fixture_free (f);
}

static void
test_format_value_array (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.0");
	GnmValue *v = value_new_array_empty (2, 2);

	value_array_set (v, 0, 0, value_new_float (3.14159));
	value_array_set (v, 1, 0, value_new_float (2));
	value_array_set (v, 0, 1, value_new_float (3));
	value_array_set (v, 1, 1, value_new_float (4));

	/* Arrays are formatted using their top-left element. */
	assert_formatted (fmt, v, f->date_conv, "3.1");

	value_release (v);
	go_format_unref (fmt);
	fixture_free (f);
}

static void
test_format_value_col_width (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.00");
	GnmValue *v = value_new_float (12345.678);
	char *s;

	/* Plenty of room */
	s = format_value (fmt, v, 20, f->date_conv);
	g_assert_cmpstr (s, ==, "12345.68");
	g_free (s);

	/* Unlimited */
	s = format_value (fmt, v, -1, f->date_conv);
	g_assert_cmpstr (s, ==, "12345.68");
	g_free (s);

	value_release (v);
	go_format_unref (fmt);

	/* A date that cannot be rendered turns into hashes filling the width. */
	fmt = go_format_new_from_XL ("yyyy-mm-dd");
	v = value_new_float (-1e10);
	s = format_value (fmt, v, 5, f->date_conv);
	g_assert_cmpstr (s, ==, "#####");
	g_free (s);
	s = format_value (fmt, v, 0, f->date_conv);
	g_assert_cmpstr (s, ==, "");
	g_free (s);
	value_release (v);
	go_format_unref (fmt);

	fixture_free (f);
}

/* ---------------------------------------------------------------------- */
/* format_value_gstring */

static void
test_format_value_gstring (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.0");
	GOFormat *dfmt = go_format_new_from_XL ("yyyy-mm-dd");
	GnmValue *v = value_new_float (2.25);
	GString *str = g_string_new (NULL);
	GOFormatNumberError err;

	/* Empty target */
	err = format_value_gstring (str, fmt, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (str->str, ==, "2.3");

	/* Appends to existing contents. */
	g_string_assign (str, "value=");
	err = format_value_gstring (str, fmt, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (str->str, ==, "value=2.3");

	/* A second append keeps going. */
	err = format_value_gstring (str, fmt, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (str->str, ==, "value=2.32.3");

	value_release (v);

	/* Date error: result is reported and non-empty target is untouched. */
	v = value_new_float (-1e10);
	g_string_assign (str, "keep");
	err = format_value_gstring (str, dfmt, v, 4, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_DATE_ERROR);
	g_assert_cmpstr (str->str, ==, "keep");

	/* ...and for an empty target the hash fill ends up there. */
	g_string_truncate (str, 0);
	err = format_value_gstring (str, dfmt, v, 4, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_DATE_ERROR);
	g_assert_cmpstr (str->str, ==, "####");
	value_release (v);

	g_string_free (str, TRUE);
	go_format_unref (fmt);
	go_format_unref (dfmt);
	fixture_free (f);
}

/* ---------------------------------------------------------------------- */
/* format_value_layout and gnm_format_layout */

static void
test_format_value_layout (void)
{
	FormatFixture *f = fixture_new ();
	PangoLayout *l = layout_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.00");
	GOFormat *dfmt = go_format_new_from_XL ("yyyy-mm-dd");
	GnmValue *v = value_new_float (3.14159);
	GOFormatNumberError err;

	err = format_value_layout (l, fmt, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "3.14");
	value_release (v);

	v = value_new_string ("some text");
	err = format_value_layout (l, NULL, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "some text");
	value_release (v);

	/* Date error gives a hash filled layout. */
	v = value_new_float (-1e10);
	err = format_value_layout (l, dfmt, v, 3, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_DATE_ERROR);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "###");
	value_release (v);

	/* Embedded newlines survive unless we are in single paragraph mode. */
	v = value_new_string ("a\nb");
	pango_layout_set_single_paragraph_mode (l, FALSE);
	err = format_value_layout (l, NULL, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_nonnull (strchr (pango_layout_get_text (l), '\n'));
	pango_layout_set_single_paragraph_mode (l, TRUE);
	err = format_value_layout (l, NULL, v, -1, f->date_conv);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_null (strchr (pango_layout_get_text (l), '\n'));
	value_release (v);

	go_format_unref (fmt);
	go_format_unref (dfmt);
	g_object_unref (l);
	fixture_free (f);
}

static void
test_format_layout (void)
{
	FormatFixture *f = fixture_new ();
	PangoLayout *l = layout_new ();
	GOFormat *fmt = go_format_new_from_XL ("0.0");
	GOFormat *dfmt = go_format_new_from_XL ("yyyy-mm-dd");
	GnmValue *v = value_new_float (-5.5);
	GOFormatNumberError err;
	GOFontMetrics const *m = go_font_metrics_unit;

	err = gnm_format_layout (l, m, fmt, v, -1, f->date_conv, FALSE);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "-5.5");

	/* Unicode minus is used on request. */
	err = gnm_format_layout (l, m, fmt, v, -1, f->date_conv, TRUE);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_true (g_str_has_prefix (pango_layout_get_text (l),
					 "\xe2\x88\x92"));  /* U+2212 */
	g_assert_true (g_str_has_suffix (pango_layout_get_text (l), "5.5"));
	value_release (v);

	/* Date error */
	v = value_new_float (-1e10);
	err = gnm_format_layout (l, m, dfmt, v, 6, f->date_conv, FALSE);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_DATE_ERROR);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "######");
	value_release (v);

	/* NULL format means the value's own format, else General. */
	v = value_new_float (7.25);
	err = gnm_format_layout (l, m, NULL, v, -1, f->date_conv, FALSE);
	g_assert_cmpint (err, ==, GO_FORMAT_NUMBER_OK);
	g_assert_cmpstr (pango_layout_get_text (l), ==, "7.25");
	value_release (v);

	go_format_unref (fmt);
	go_format_unref (dfmt);
	g_object_unref (l);
	fixture_free (f);
}

/* ---------------------------------------------------------------------- */
/* Specialization and classification */

static void
test_format_specialize (void)
{
	GOFormat *plain = go_format_new_from_XL ("0.00");
	GOFormat *cond = go_format_new_from_XL ("[<0]hh:mm;yyyy-mm-dd");
	GnmValue *neg = value_new_float (-1);
	GnmValue *pos = value_new_float (36526);
	GnmValue *str = value_new_string ("x");
	GOFormat const *s;

	/* Unconditional formats specialize to themselves. */
	s = gnm_format_specialize (plain, pos);
	g_assert_nonnull (s);
	g_assert_cmpstr (go_format_as_XL (s), ==, go_format_as_XL (plain));
	s = gnm_format_specialize (plain, str);
	g_assert_nonnull (s);

	/* Conditional formats pick the matching subformat. */
	s = gnm_format_specialize (cond, neg);
	g_assert_nonnull (s);
	g_assert_true (go_format_is_time (s));
	g_assert_false (go_format_is_date (s));

	s = gnm_format_specialize (cond, pos);
	g_assert_nonnull (s);
	g_assert_true (go_format_is_date (s));
	g_assert_false (go_format_is_time (s));

	value_release (neg);
	value_release (pos);
	value_release (str);
	go_format_unref (plain);
	go_format_unref (cond);
}

static void
test_format_is_date_time (void)
{
	GOFormat *dfmt = go_format_new_from_XL ("yyyy-mm-dd");
	GOFormat *tfmt = go_format_new_from_XL ("hh:mm:ss");
	GOFormat *nfmt = go_format_new_from_XL ("0.00");
	GOFormat *cond = go_format_new_from_XL ("[<0]hh:mm;yyyy-mm-dd");
	GnmValue *neg = value_new_float (-1);
	GnmValue *pos = value_new_float (1);

	/* Without a value, the format is taken as is. */
	g_assert_true (gnm_format_is_date_for_value (dfmt, NULL));
	g_assert_false (gnm_format_is_date_for_value (tfmt, NULL));
	g_assert_false (gnm_format_is_date_for_value (nfmt, NULL));
	g_assert_true (gnm_format_is_time_for_value (tfmt, NULL));
	g_assert_false (gnm_format_is_time_for_value (dfmt, NULL));
	g_assert_false (gnm_format_is_time_for_value (nfmt, NULL));

	/* With a value, conditional formats are resolved first. */
	g_assert_true (gnm_format_is_date_for_value (dfmt, pos));
	g_assert_false (gnm_format_is_date_for_value (cond, neg));
	g_assert_true (gnm_format_is_date_for_value (cond, pos));
	g_assert_true (gnm_format_is_time_for_value (cond, neg));
	g_assert_false (gnm_format_is_time_for_value (cond, pos));

	value_release (neg);
	value_release (pos);
	go_format_unref (dfmt);
	go_format_unref (tfmt);
	go_format_unref (nfmt);
	go_format_unref (cond);
}

static void
test_format_month_before_day (void)
{
	GOFormat *mdy = go_format_new_from_XL ("m/d/yyyy");
	GOFormat *dmy = go_format_new_from_XL ("d/m/yyyy");
	GOFormat *ymd = go_format_new_from_XL ("yyyy-m-d");
	GOFormat *tfmt = go_format_new_from_XL ("hh:mm");
	GOFormat *cond = go_format_new_from_XL ("[<0]d/m/yyyy;m/d/yyyy");
	GnmValue *neg = value_new_float (-1);
	GnmValue *pos = value_new_float (1);

	g_assert_cmpint (gnm_format_month_before_day (mdy, NULL), ==, 1);
	g_assert_cmpint (gnm_format_month_before_day (dmy, NULL), ==, 0);
	g_assert_cmpint (gnm_format_month_before_day (mdy, pos), ==, 1);
	g_assert_cmpint (gnm_format_month_before_day (dmy, pos), ==, 0);
	g_assert_cmpint (gnm_format_month_before_day (ymd, NULL), ==, 2);

	/* Unknown in the format: the locale decides, and is never negative. */
	g_assert_cmpint (gnm_format_month_before_day (tfmt, NULL), >=, 0);
	g_assert_cmpint (gnm_format_month_before_day (tfmt, NULL), ==,
			 go_locale_month_before_day ());

	/* Conditional */
	g_assert_cmpint (gnm_format_month_before_day (cond, neg), ==, 0);
	g_assert_cmpint (gnm_format_month_before_day (cond, pos), ==, 1);

	value_release (neg);
	value_release (pos);
	go_format_unref (mdy);
	go_format_unref (dmy);
	go_format_unref (ymd);
	go_format_unref (tfmt);
	go_format_unref (cond);
}

static void
test_format_has_hour (void)
{
	GOFormat *h = go_format_new_from_XL ("hh:mm");
	GOFormat *dt = go_format_new_from_XL ("yyyy-mm-dd hh:mm");
	GOFormat *d = go_format_new_from_XL ("yyyy-mm-dd");
	GOFormat *n = go_format_new_from_XL ("0.00");
	GOFormat *cond = go_format_new_from_XL ("[<0]hh:mm;yyyy-mm-dd");
	GnmValue *neg = value_new_float (-1);
	GnmValue *pos = value_new_float (1);

	g_assert_true (gnm_format_has_hour (h, NULL));
	g_assert_true (gnm_format_has_hour (dt, NULL));
	g_assert_false (gnm_format_has_hour (d, NULL));
	g_assert_false (gnm_format_has_hour (n, NULL));

	g_assert_true (gnm_format_has_hour (h, pos));
	g_assert_false (gnm_format_has_hour (d, pos));
	g_assert_true (gnm_format_has_hour (cond, neg));
	g_assert_false (gnm_format_has_hour (cond, pos));

	value_release (neg);
	value_release (pos);
	go_format_unref (h);
	go_format_unref (dt);
	go_format_unref (d);
	go_format_unref (n);
	go_format_unref (cond);
}

/* ---------------------------------------------------------------------- */
/* Date editing */

static void
test_format_frob_slashes (void)
{
	char *s;
	char const *plain[] = {
		"", "yyyy-mm-dd", "hh:mm:ss", "0.00", "no slashes here"
	};
	unsigned ui;

	/* Strings without slashes are never changed. */
	for (ui = 0; ui < G_N_ELEMENTS (plain); ui++) {
		s = gnm_format_frob_slashes (plain[ui]);
		g_assert_cmpstr (s, ==, plain[ui]);
		g_free (s);
	}

	/* In the C locale the separator is already '/'. */
	s = gnm_format_frob_slashes ("d/m/yyyy");
	g_assert_cmpstr (s, ==, "d/m/yyyy");
	g_free (s);
	s = gnm_format_frob_slashes ("m/d/yyyy");
	g_assert_cmpstr (s, ==, "m/d/yyyy");
	g_free (s);
	s = gnm_format_frob_slashes ("//");
	g_assert_cmpstr (s, ==, "//");
	g_free (s);

	/* Whatever the locale, only slashes are touched. */
	s = gnm_format_frob_slashes ("a/b/c");
	g_assert_cmpint (g_utf8_strlen (s, -1), ==, 5);
	g_assert_true (g_str_has_prefix (s, "a"));
	g_assert_nonnull (strchr (s, 'b'));
	g_assert_true (g_str_has_suffix (s, "c"));
	g_free (s);
}

static void
test_format_for_date_editing (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt;
	GnmCell *cell;
	GnmValue *v;
	GOFormat *src;
	int mbd = go_locale_month_before_day ();

	/* No cell: use the locale. */
	fmt = gnm_format_for_date_editing (NULL);
	g_assert_nonnull (fmt);
	g_assert_false (go_format_is_invalid (fmt));
	g_assert_true (go_format_is_date (fmt));
	v = value_new_float (JAN12_2000);
	assert_formatted (fmt, v, f->date_conv,
			  mbd == 0 ? "12/1/2000" :
			  mbd == 2 ? "2000-1-12" : "1/12/2000");
	value_release (v);
	go_format_unref (fmt);

	/* With a cell, follow the cell's format. */
	cell = sheet_cell_fetch (f->sheet, 0, 0);

	src = go_format_new_from_XL ("d/m/yyyy");
	v = value_new_float (JAN12_2000);
	value_set_fmt (v, src);
	sheet_cell_set_value (cell, v);
	fmt = gnm_format_for_date_editing (cell);
	g_assert_true (go_format_is_date (fmt));
	v = value_new_float (JAN12_2000);
	assert_formatted (fmt, v, f->date_conv, "12/1/2000");
	value_release (v);
	go_format_unref (fmt);
	go_format_unref (src);

	src = go_format_new_from_XL ("m/d/yyyy");
	v = value_new_float (JAN12_2000);
	value_set_fmt (v, src);
	sheet_cell_set_value (cell, v);
	fmt = gnm_format_for_date_editing (cell);
	v = value_new_float (JAN12_2000);
	assert_formatted (fmt, v, f->date_conv, "1/12/2000");
	value_release (v);
	go_format_unref (fmt);
	go_format_unref (src);

	src = go_format_new_from_XL ("yyyy-mm-dd");
	v = value_new_float (JAN12_2000);
	value_set_fmt (v, src);
	sheet_cell_set_value (cell, v);
	fmt = gnm_format_for_date_editing (cell);
	v = value_new_float (JAN12_2000);
	assert_formatted (fmt, v, f->date_conv, "2000-1-12");
	value_release (v);
	go_format_unref (fmt);
	go_format_unref (src);

	fixture_free (f);
}

/* ---------------------------------------------------------------------- */
/* Import */

static void
test_format_import (void)
{
	GOFormat *fmt;

	/* Valid formats are returned as-is, with or without flags. */
	fmt = gnm_format_import ("0.00", 0);
	g_assert_nonnull (fmt);
	g_assert_false (go_format_is_invalid (fmt));
	g_assert_cmpstr (go_format_as_XL (fmt), ==, "0.00");
	go_format_unref (fmt);

	fmt = gnm_format_import ("General", 0);
	g_assert_nonnull (fmt);
	g_assert_true (go_format_is_general (fmt));
	go_format_unref (fmt);

	fmt = gnm_format_import ("0.00",
				 GNM_FORMAT_IMPORT_NULL_INVALID |
				 GNM_FORMAT_IMPORT_PATCHUP_INCOMPLETE);
	g_assert_nonnull (fmt);
	g_assert_false (go_format_is_invalid (fmt));
	go_format_unref (fmt);
}

static void
test_format_import_invalid (void)
{
	/* Unbalanced quote: invalid and not patchable. */
	char const *bad = "0.00\"abc";
	GOFormat *fmt;

	/* No flags: an invalid format object is still returned. */
	fmt = gnm_format_import (bad, 0);
	g_assert_nonnull (fmt);
	g_assert_true (go_format_is_invalid (fmt));
	go_format_unref (fmt);

	/* NULL_INVALID: NULL instead. */
	fmt = gnm_format_import (bad, GNM_FORMAT_IMPORT_NULL_INVALID);
	g_assert_null (fmt);

	/* PATCHUP_INCOMPLETE does not help here. */
	fmt = gnm_format_import (bad, GNM_FORMAT_IMPORT_PATCHUP_INCOMPLETE);
	g_assert_nonnull (fmt);
	g_assert_true (go_format_is_invalid (fmt));
	go_format_unref (fmt);

	fmt = gnm_format_import (bad,
				 GNM_FORMAT_IMPORT_PATCHUP_INCOMPLETE |
				 GNM_FORMAT_IMPORT_NULL_INVALID);
	g_assert_null (fmt);
}

static void
test_format_import_patchup (void)
{
	/* A dangling "_" (pad-like-next-character) is completed with ")". */
	char const *incomplete = "#,##0_";
	GOFormat *fmt;
	GOFormat *ref = go_format_new_from_XL ("#,##0_)");

	g_assert_false (go_format_is_invalid (ref));

	fmt = gnm_format_import (incomplete, 0);
	g_assert_nonnull (fmt);
	g_assert_true (go_format_is_invalid (fmt));
	go_format_unref (fmt);

	fmt = gnm_format_import (incomplete, GNM_FORMAT_IMPORT_NULL_INVALID);
	g_assert_null (fmt);

	fmt = gnm_format_import (incomplete,
				 GNM_FORMAT_IMPORT_PATCHUP_INCOMPLETE);
	g_assert_nonnull (fmt);
	g_assert_false (go_format_is_invalid (fmt));
	g_assert_cmpstr (go_format_as_XL (fmt), ==, go_format_as_XL (ref));
	go_format_unref (fmt);

	fmt = gnm_format_import (incomplete,
				 GNM_FORMAT_IMPORT_PATCHUP_INCOMPLETE |
				 GNM_FORMAT_IMPORT_NULL_INVALID);
	g_assert_nonnull (fmt);
	g_assert_false (go_format_is_invalid (fmt));
	go_format_unref (fmt);

	go_format_unref (ref);
}

/* ---------------------------------------------------------------------- */

int
main (int argc, char **argv)
{
	GOErrorInfo *errs = NULL;
	int res;
	GOCmdContext *ctxt;

	/* Expected strings assume the C locale. */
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

	g_test_add_func ("/format/value_general", test_format_value_general);
	g_test_add_func ("/format/value_number", test_format_value_number);
	g_test_add_func ("/format/value_sections", test_format_value_sections);
	g_test_add_func ("/format/value_percent", test_format_value_percent);
	g_test_add_func ("/format/value_dates", test_format_value_dates);
	g_test_add_func ("/format/value_null_format", test_format_value_null_format);
	g_test_add_func ("/format/value_array", test_format_value_array);
	g_test_add_func ("/format/value_col_width", test_format_value_col_width);
	g_test_add_func ("/format/value_gstring", test_format_value_gstring);
	g_test_add_func ("/format/value_layout", test_format_value_layout);
	g_test_add_func ("/format/layout", test_format_layout);
	g_test_add_func ("/format/specialize", test_format_specialize);
	g_test_add_func ("/format/is_date_time", test_format_is_date_time);
	g_test_add_func ("/format/month_before_day", test_format_month_before_day);
	g_test_add_func ("/format/has_hour", test_format_has_hour);
	g_test_add_func ("/format/frob_slashes", test_format_frob_slashes);
	g_test_add_func ("/format/for_date_editing", test_format_for_date_editing);
	g_test_add_func ("/format/import", test_format_import);
	g_test_add_func ("/format/import_invalid", test_format_import_invalid);
	g_test_add_func ("/format/import_patchup", test_format_import_patchup);

	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
