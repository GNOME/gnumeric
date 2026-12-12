/*
 * test-format.c: Tests for the Gnumeric format API (gnm-format.h).
 *
 * The tests use the GLib test framework and register under /format/.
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

static void
test_format_value_general (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat const *fmt = go_format_general ();
	GnmValue *v;

	v = value_new_float (123.5);
	assert_formatted (fmt, v, f->date_conv, "123.5");
	value_release (v);

	v = value_new_float (0.0);
	assert_formatted (fmt, v, f->date_conv, "0");
	value_release (v);

	v = value_new_string ("hello");
	assert_formatted (fmt, v, f->date_conv, "hello");
	value_release (v);

	v = value_new_bool (TRUE);
	assert_formatted (fmt, v, f->date_conv, "TRUE");
	value_release (v);

	v = value_new_error_std (NULL, GNM_ERROR_DIV0);
	assert_formatted (fmt, v, f->date_conv, "#DIV/0!");
	value_release (v);

	fixture_free (f);
}

static void
test_format_value_number (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt;
	GnmValue *v;

	fmt = go_format_new_from_XL ("0.00");
	v = value_new_float (12.3);
	assert_formatted (fmt, v, f->date_conv, "12.30");
	value_release (v);
	go_format_unref (fmt);

	fmt = go_format_new_from_XL ("0");
	v = value_new_float (12.7);
	assert_formatted (fmt, v, f->date_conv, "13");
	value_release (v);
	go_format_unref (fmt);

	fmt = go_format_new_from_XL ("#,##0");
	v = value_new_float (1234567.0);
	assert_formatted (fmt, v, f->date_conv, "1,234,567");
	value_release (v);
	go_format_unref (fmt);

	fixture_free (f);
}

static void
test_format_value_percent (void)
{
	FormatFixture *f = fixture_new ();
	GOFormat *fmt;
	GnmValue *v;

	fmt = go_format_new_from_XL ("0%");
	v = value_new_float (0.25);
	assert_formatted (fmt, v, f->date_conv, "25%");
	value_release (v);
	go_format_unref (fmt);

	fmt = go_format_new_from_XL ("0.00%");
	v = value_new_float (0.1234);
	assert_formatted (fmt, v, f->date_conv, "12.34%");
	value_release (v);
	go_format_unref (fmt);

	fixture_free (f);
}

static void
test_format_import (void)
{
	GOFormat *fmt;

	fmt = gnm_format_import ("0.00", 0);
	g_assert_nonnull (fmt);
	go_format_unref (fmt);

	fmt = gnm_format_import ("General", 0);
	g_assert_nonnull (fmt);
	go_format_unref (fmt);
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
	g_test_set_nonfatal_assertions ();

	ctxt = GO_CMD_CONTEXT (gnm_cmd_context_stderr_new ());
	gnm_plugins_init (ctxt);
	go_plugin_db_activate_plugin_list (go_plugins_get_available_plugins (), &errs);
	if (errs != NULL)
		go_error_info_free (errs);

	g_test_add_func ("/format/value_general", test_format_value_general);
	g_test_add_func ("/format/value_number", test_format_value_number);
	g_test_add_func ("/format/value_percent", test_format_value_percent);
	g_test_add_func ("/format/import", test_format_import);

	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
