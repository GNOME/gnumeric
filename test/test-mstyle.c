/*
 * test-mstyle.c: Tests for the Gnumeric style API.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /mstyle/.
 *
 * Note that colours, borders, formats and font names are interned and
 * compared by identity, so most tests use scalar elements or styles
 * derived via gnm_style_dup.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <libgnumeric.h>
#include <goffice/goffice.h>
#include <command-context-stderr.h>
#include <gnm-plugin.h>
#include <mstyle.h>
#include <style.h>
#include <style-color.h>
#include <style-border.h>
#include <sheet.h>
#include <sheet-style.h>
#include <workbook.h>
#include <gnumeric-conf.h>

#include <string.h>

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	Sheet *sheet2;
	PangoContext *context;
} MStyleFixture;

static MStyleFixture *
fixture_new (void)
{
	MStyleFixture *f = g_new0 (MStyleFixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1,
				       GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f->sheet2 = workbook_sheet_add (f->wb, -1,
					GNM_DEFAULT_COLS, GNM_DEFAULT_ROWS);
	f->context = gnm_pango_context_get ();

	return f;
}

static void
fixture_free (MStyleFixture *f)
{
	g_object_unref (f->context);
	g_object_unref (f->wb);
	g_free (f);
}

// -------------------------------------------------------------------------

static void
test_new (void)
{
	GnmStyle *style = gnm_style_new ();
	GnmStyle *dflt;
	int e;

	// A fresh style has no elements set.
	g_assert (!gnm_style_is_complete (style));
	for (e = MSTYLE_COLOR_BACK; e < MSTYLE_ELEMENT_MAX; e++)
		g_assert (!gnm_style_is_element_set (style, e));

	gnm_style_set_font_name (style, "Serif");
	gnm_style_set_font_size (style, 13.5);
	gnm_style_set_font_bold (style, TRUE);
	gnm_style_set_font_italic (style, TRUE);
	gnm_style_set_font_uline (style, UNDERLINE_SINGLE);
	gnm_style_set_font_strike (style, TRUE);
	gnm_style_set_font_script (style, GO_FONT_SCRIPT_SUPER);
	gnm_style_set_format_text (style, "0.00");
	gnm_style_set_align_h (style, GNM_HALIGN_CENTER);
	gnm_style_set_align_v (style, GNM_VALIGN_CENTER);
	gnm_style_set_indent (style, 3);
	gnm_style_set_rotation (style, 45);
	gnm_style_set_text_dir (style, GNM_TEXT_DIR_RTL);
	gnm_style_set_wrap_text (style, TRUE);
	gnm_style_set_shrink_to_fit (style, TRUE);
	gnm_style_set_contents_locked (style, FALSE);
	gnm_style_set_contents_hidden (style, TRUE);

	g_assert_cmpstr (gnm_style_get_font_name (style), ==, "Serif");
	g_assert_cmpfloat (gnm_style_get_font_size (style), ==, 13.5);
	g_assert (gnm_style_get_font_bold (style));
	g_assert (gnm_style_get_font_italic (style));
	g_assert_cmpint (gnm_style_get_font_uline (style), ==,
			 UNDERLINE_SINGLE);
	g_assert (gnm_style_get_font_strike (style));
	g_assert_cmpint (gnm_style_get_font_script (style), ==,
			 GO_FONT_SCRIPT_SUPER);
	g_assert (!go_format_is_general (gnm_style_get_format (style)));
	g_assert_cmpint (gnm_style_get_align_h (style), ==, GNM_HALIGN_CENTER);
	g_assert_cmpint (gnm_style_get_align_v (style), ==, GNM_VALIGN_CENTER);
	g_assert_cmpint (gnm_style_get_indent (style), ==, 3);
	g_assert_cmpint (gnm_style_get_rotation (style), ==, 45);
	g_assert_cmpint (gnm_style_get_text_dir (style), ==, GNM_TEXT_DIR_RTL);
	g_assert (gnm_style_get_wrap_text (style));
	g_assert (gnm_style_get_effective_wrap_text (style));
	g_assert (gnm_style_get_shrink_to_fit (style));
	g_assert (!gnm_style_get_contents_locked (style));
	g_assert (gnm_style_get_contents_hidden (style));

	// Elements can be unset again.
	gnm_style_unset_element (style, MSTYLE_FONT_BOLD);
	g_assert (!gnm_style_is_element_set (style, MSTYLE_FONT_BOLD));
	g_assert (gnm_style_is_element_set (style, MSTYLE_FONT_ITALIC));
	gnm_style_unset_element (style, MSTYLE_FONT_ITALIC);
	g_assert (!gnm_style_is_element_set (style, MSTYLE_FONT_ITALIC));

	gnm_style_unref (style);

	// A default style has every element set.
	dflt = gnm_style_new_default ();
	g_assert (gnm_style_is_complete (dflt));
	for (e = MSTYLE_COLOR_BACK; e < MSTYLE_ELEMENT_MAX; e++)
		g_assert (gnm_style_is_element_set (dflt, e));
	g_assert (go_format_is_general (gnm_style_get_format (dflt)));
	gnm_style_unref (dflt);
}

static void
test_dup (void)
{
	GnmStyle *a = gnm_style_new ();
	GnmStyle *b;

	gnm_style_set_font_bold (a, TRUE);
	gnm_style_set_indent (a, 2);
	gnm_style_set_format_text (a, "0.00");

	b = gnm_style_dup (a);
	g_assert (b != a);
	g_assert (gnm_style_eq (a, a));
	g_assert (!gnm_style_eq (a, b));
	g_assert (gnm_style_equal (a, b));
	g_assert (gnm_style_equal_XL (a, b));
	g_assert_cmpuint (gnm_style_hash (a), ==, gnm_style_hash (b));
	g_assert_cmpuint (gnm_style_hash_XL (a), ==, gnm_style_hash_XL (b));

	// The duplicate is independent for scalars...
	gnm_style_set_indent (b, 7);
	g_assert (!gnm_style_equal (a, b));
	g_assert_cmpint (gnm_style_get_indent (a), ==, 2);
	g_assert_cmpint (gnm_style_get_indent (b), ==, 7);

	// ... but shares interned objects such as the format.
	g_assert (gnm_style_get_format (a) == gnm_style_get_format (b));

	gnm_style_unref (b);
	gnm_style_unref (a);
}

static void
test_merge (void)
{
	GnmStyle *base = gnm_style_new ();
	GnmStyle *overlay = gnm_style_new ();
	GnmStyle *merged;
	GnmStyle *src;

	gnm_style_set_font_bold (base, TRUE);
	gnm_style_set_font_size (base, 20);
	gnm_style_set_align_h (base, GNM_HALIGN_RIGHT);

	gnm_style_set_font_size (overlay, 10);
	gnm_style_set_font_italic (overlay, TRUE);

	// The overlay wins for elements it sets; the base supplies the rest.
	merged = gnm_style_new_merged (base, overlay);
	g_assert (gnm_style_get_font_bold (merged));
	g_assert_cmpfloat (gnm_style_get_font_size (merged), ==, 10);
	g_assert (gnm_style_get_font_italic (merged));
	g_assert_cmpint (gnm_style_get_align_h (merged), ==, GNM_HALIGN_RIGHT);
	g_assert (!gnm_style_is_element_set (merged, MSTYLE_FONT_NAME));
	gnm_style_unref (merged);

	// Merge applies to an existing style.
	gnm_style_merge (base, overlay);
	g_assert_cmpfloat (gnm_style_get_font_size (base), ==, 10);
	g_assert (gnm_style_get_font_italic (base));
	g_assert (gnm_style_get_font_bold (base));

	// merge_element copies a single element, or nothing if unset.
	src = gnm_style_new ();
	gnm_style_set_font_italic (src, FALSE);
	gnm_style_merge_element (base, src, MSTYLE_FONT_ITALIC);
	g_assert (!gnm_style_get_font_italic (base));
	gnm_style_merge_element (base, src, MSTYLE_FONT_SCRIPT);
	g_assert (!gnm_style_is_element_set (base, MSTYLE_FONT_SCRIPT));

	gnm_style_unref (src);
	gnm_style_unref (overlay);
	gnm_style_unref (base);
}

static void
test_equal (void)
{
	GnmStyle *a = gnm_style_new ();
	GnmStyle *b = gnm_style_new ();
	GnmStyle *c;

	gnm_style_set_font_bold (a, TRUE);
	gnm_style_set_indent (a, 1);
	gnm_style_set_font_bold (b, TRUE);
	gnm_style_set_indent (b, 1);

	g_assert (gnm_style_equal (a, b));
	g_assert (gnm_style_equal_XL (a, b));
	g_assert (gnm_style_equal_elem (a, b, MSTYLE_FONT_BOLD));
	g_assert (gnm_style_equal_elem (a, b, MSTYLE_FONT_ITALIC));

	gnm_style_set_indent (b, 2);
	g_assert (!gnm_style_equal (a, b));
	g_assert (!gnm_style_equal_XL (a, b));
	g_assert (!gnm_style_equal_elem (a, b, MSTYLE_INDENT));

	// Elements outside the Excel subset affect only gnm_style_equal.
	c = gnm_style_dup (a);
	gnm_style_set_hlink (c, NULL);
	g_assert (!gnm_style_equal (a, c));
	g_assert (gnm_style_equal_XL (a, c));
	g_assert (!gnm_style_equal_elem (a, c, MSTYLE_HLINK));

	gnm_style_unref (c);
	gnm_style_unref (b);
	gnm_style_unref (a);
}

static void
test_hash_cmp (void)
{
	GnmStyle *a = gnm_style_new ();
	GnmStyle *b = gnm_style_new ();
	int ab, ba;

	gnm_style_set_font_bold (a, TRUE);
	gnm_style_set_indent (a, 3);
	gnm_style_set_font_bold (b, TRUE);
	gnm_style_set_indent (b, 3);

	g_assert_cmpuint (gnm_style_hash (a), ==, gnm_style_hash (b));
	g_assert_cmpuint (gnm_style_hash_XL (a), ==, gnm_style_hash_XL (b));

	gnm_style_set_indent (b, 4);
	g_assert_cmpuint (gnm_style_hash (a), !=, gnm_style_hash (b));

	// The ordering is antisymmetric; the primitive used to return -1
	// for both directions.
	g_assert_cmpint (gnm_style_cmp (a, a), ==, 0);
	ab = gnm_style_cmp (a, b);
	ba = gnm_style_cmp (b, a);
	g_assert ((ab < 0 && ba > 0) || (ab > 0 && ba < 0));

	gnm_style_unref (b);
	gnm_style_unref (a);
}

static void
test_find (void)
{
	GnmStyle *a = gnm_style_new ();
	GnmStyle *b = gnm_style_new ();
	GnmStyle *acc = gnm_style_new ();
	GnmStyle *overlay = gnm_style_new ();
	unsigned diffs, conflicts;

	gnm_style_set_font_bold (a, TRUE);
	gnm_style_set_indent (a, 2);
	gnm_style_set_font_bold (b, TRUE);

	diffs = gnm_style_find_differences (a, b, FALSE);
	g_assert (diffs & (1u << MSTYLE_INDENT));
	g_assert (!(diffs & (1u << MSTYLE_FONT_BOLD)));

	gnm_style_set_indent (b, 2);
	g_assert_cmpuint (gnm_style_find_differences (a, b, FALSE), ==, 0);

	// Conflicts: missing elements are copied, differing ones flagged.
	gnm_style_set_font_bold (acc, TRUE);
	gnm_style_set_indent (acc, 1);
	gnm_style_set_indent (overlay, 9);
	gnm_style_set_font_size (overlay, 20);

	conflicts = gnm_style_find_conflicts (acc, overlay, 0);
	g_assert_cmpuint (conflicts, ==, 1u << MSTYLE_INDENT);
	g_assert (gnm_style_is_element_set (acc, MSTYLE_FONT_SIZE));
	g_assert_cmpfloat (gnm_style_get_font_size (acc), ==, 20);
	g_assert_cmpint (gnm_style_get_indent (acc), ==, 1);

	// Pre-flagged elements are neither copied nor flagged again.
	gnm_style_unset_element (acc, MSTYLE_INDENT);
	conflicts = gnm_style_find_conflicts (acc, overlay, 1u << MSTYLE_INDENT);
	g_assert_cmpuint (conflicts, ==, 1u << MSTYLE_INDENT);
	g_assert (!gnm_style_is_element_set (acc, MSTYLE_INDENT));

	gnm_style_unref (overlay);
	gnm_style_unref (acc);
	gnm_style_unref (b);
	gnm_style_unref (a);
}

static void
test_font (void)
{
	MStyleFixture *f = fixture_new ();
	GnmStyle *style = gnm_style_new_default ();
	PangoAttrList *attrs;

	g_assert_nonnull (gnm_style_get_font_name (style));
	g_assert_nonnull (gnm_style_get_font (style, f->context));

	gnm_style_set_font_name (style, "Monospace");
	g_assert_cmpstr (gnm_style_get_font_name (style), ==, "Monospace");
	gnm_style_set_font_size (style, 21.5);
	g_assert_cmpfloat (gnm_style_get_font_size (style), ==, 21.5);
	gnm_style_set_font_bold (style, TRUE);
	g_assert (gnm_style_get_font_bold (style));

	// Attribute lists are built on demand and cached.
	attrs = gnm_style_get_pango_attrs (style, f->context, 1.0);
	g_assert_nonnull (attrs);
	pango_attr_list_unref (attrs);

	g_assert_cmpint (gnm_style_get_pango_height (style, f->context, 1.0),
			 >, 0);

	gnm_style_unref (style);
	fixture_free (f);
}

static void
test_format (void)
{
	GnmStyle *style = gnm_style_new_default ();

	gnm_style_set_format_text (style, "0.00");
	g_assert (!go_format_is_general (gnm_style_get_format (style)));

	gnm_style_set_format (style, go_format_general ());
	g_assert (go_format_is_general (gnm_style_get_format (style)));

	// Wrapping is effective for justify alignments too.
	gnm_style_set_wrap_text (style, FALSE);
	gnm_style_set_align_v (style, GNM_VALIGN_JUSTIFY);
	g_assert (gnm_style_get_effective_wrap_text (style));

	gnm_style_set_align_v (style, GNM_VALIGN_BOTTOM);
	gnm_style_set_align_h (style, GNM_HALIGN_JUSTIFY);
	g_assert (gnm_style_get_effective_wrap_text (style));

	gnm_style_set_align_h (style, GNM_HALIGN_LEFT);
	g_assert (!gnm_style_get_effective_wrap_text (style));
	gnm_style_set_wrap_text (style, TRUE);
	g_assert (gnm_style_get_effective_wrap_text (style));

	gnm_style_set_text_dir (style, GNM_TEXT_DIR_LTR);
	g_assert_cmpint (gnm_style_get_text_dir (style), ==, GNM_TEXT_DIR_LTR);

	gnm_style_unref (style);
}

static void
test_colors (void)
{
	GnmStyle *style = gnm_style_new ();
	GnmStyle *dflt = gnm_style_new_default ();
	GnmColor *red = gnm_color_new_rgb8 (0xff, 0x00, 0x00);
	GnmColor *blue = gnm_color_new_rgb8 (0x00, 0x00, 0xff);
	GnmColor *green = gnm_color_new_rgb8 (0x00, 0xff, 0x00);
	GnmBorder *thick;

	gnm_style_set_back_color (style, red);
	g_assert (gnm_style_get_back_color (style) == red);

	// Setting again releases the old colour and installs the new one.
	gnm_style_set_back_color (style, blue);
	g_assert (gnm_style_get_back_color (style) == blue);

	gnm_style_set_font_color (style, green);
	g_assert (gnm_style_get_font_color (style) == green);

	gnm_style_set_pattern_color (style, gnm_color_new_white ());
	g_assert_nonnull (gnm_style_get_pattern_color (style));

	// Borders.
	thick = gnm_style_border_fetch (GNM_STYLE_BORDER_THICK,
					gnm_color_new_black (),
					GNM_STYLE_BORDER_HORIZONTAL);
	g_assert_nonnull (thick);
	gnm_style_set_border (style, MSTYLE_BORDER_TOP, thick);
	g_assert (gnm_style_get_border (style, MSTYLE_BORDER_TOP) == thick);
	g_assert (!gnm_style_border_is_blank
		(gnm_style_get_border (style, MSTYLE_BORDER_TOP)));
	g_assert (gnm_style_border_visible_in_blank
		(gnm_style_get_border (style, MSTYLE_BORDER_TOP)));
	g_assert (gnm_style_is_element_set (style, MSTYLE_BORDER_TOP));

	// A default style is not visible in a blank cell; a pattern makes
	// it visible.
	gnm_style_set_pattern (dflt, 0);
	g_assert (!gnm_style_visible_in_blank (dflt));
	gnm_style_set_pattern (dflt, 1);
	g_assert_cmpint (gnm_style_get_pattern (dflt), ==, 1);
	g_assert (gnm_style_visible_in_blank (dflt));

	gnm_style_unref (dflt);
	gnm_style_unref (style);
}

static void
test_link (void)
{
	MStyleFixture *f = fixture_new ();
	GnmStyle *style = gnm_style_new ();
	GnmStyle *base;
	GnmStyle *dup;

	gnm_style_set_font_bold (style, TRUE);
	base = gnm_style_dup (style);

	// Registering the style links it into the sheet and its hash.
	style = sheet_style_find (f->sheet, style);
	g_assert (gnm_style_is_element_set (style, MSTYLE_FONT_BOLD));

	// Extra links are tracked.
	gnm_style_link (style);
	gnm_style_unlink (style);

	// Linking the same style into another sheet duplicates it.
	gnm_style_ref (style);
	dup = gnm_style_link_sheet (style, f->sheet2);
	g_assert (dup != style);
	g_assert (gnm_style_equal (dup, base));

	// dup is not registered in the second sheet's hash, so abandon the
	// link before dropping the reference.
	gnm_style_abandon_link (dup);
	gnm_style_unref (dup);

	// The last unlink unregisters from the sheet and frees the style.
	gnm_style_unlink (style);
	gnm_style_unref (base);

	fixture_free (f);
}

static void
test_equal_header (void)
{
	GnmStyle *a = gnm_style_new_default ();
	GnmStyle *b = gnm_style_new_default ();
	GnmStyle *c = gnm_style_new_default ();

	// Identical default styles match as headers...
	g_assert (gnm_style_equal_header (a, b, TRUE));
	g_assert (gnm_style_equal_header (a, b, FALSE));

	// ... but a font difference does not.
	gnm_style_set_font_bold (c, !gnm_style_get_font_bold (c));
	g_assert (!gnm_style_equal_header (a, c, TRUE));
	g_assert (!gnm_style_equal_header (a, c, FALSE));

	gnm_style_unref (c);
	gnm_style_unref (b);
	gnm_style_unref (a);
}

// -------------------------------------------------------------------------

static void
register_mstyle_tests (void)
{
	g_test_add_func ("/mstyle/new", test_new);
	g_test_add_func ("/mstyle/dup", test_dup);
	g_test_add_func ("/mstyle/merge", test_merge);
	g_test_add_func ("/mstyle/equal", test_equal);
	g_test_add_func ("/mstyle/hash-cmp", test_hash_cmp);
	g_test_add_func ("/mstyle/find", test_find);
	g_test_add_func ("/mstyle/font", test_font);
	g_test_add_func ("/mstyle/format", test_format);
	g_test_add_func ("/mstyle/colors", test_colors);
	g_test_add_func ("/mstyle/link", test_link);
	g_test_add_func ("/mstyle/equal-header", test_equal_header);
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

	register_mstyle_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
