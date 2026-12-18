/*
 * style.c: Style resource management
 *
 * Author:
 *  Miguel de Icaza (miguel@gnu.org)
 *  (C) 1998-2004 Miguel de Icaza
 *  Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 */
#include <gnumeric-config.h>
#include <glib/gi18n-lib.h>
#include <gnumeric.h>
#include <style.h>

#include <gnm-format.h>
#include <style-color.h>
#include <application.h>
#include <sheet.h>
#include <cell.h>
#include <value.h>

#include <gui-util.h>
#include <mathfunc.h>
#include <gnumeric-conf.h>

#include <pango/pangocairo.h>
#include <gdk/gdk.h>
#include <string.h>
#include <goffice/goffice.h>

#undef DEBUG_REF_COUNT
#undef DEBUG_FONTS

static GHashTable *style_font_hash;
static GHashTable *style_font_negative_hash;

double gnm_font_default_width;
static char *gnumeric_default_font_name;
static double gnumeric_default_font_size;

static GObjectClass *gnm_font_parent_class;

typedef struct {
	GObjectClass parent;
} GnmFontClass;

static void
gnm_font_finalize (GObject *obj)
{
	GnmFont *font = GNM_FONT (obj);

	if (font->go.font) {
		go_font_unref (font->go.font);
		font->go.font = NULL;
	}

	if (font->go.metrics) {
		go_font_metrics_free (font->go.metrics);
		font->go.metrics = NULL;
	}

	g_clear_object (&font->context);

	g_free (font->font_name);
	font->font_name = NULL;

	gnm_font_parent_class->finalize (obj);
}

static void
gnm_font_class_init (GnmFontClass *klass)
{
	GObjectClass *gobject_class = G_OBJECT_CLASS (klass);

	gnm_font_parent_class = g_type_class_peek_parent (gobject_class);
	gobject_class->finalize = gnm_font_finalize;
}

GSF_CLASS (GnmFont, gnm_font, gnm_font_class_init, NULL, G_TYPE_OBJECT)

/* This is very ad hoc - throw it away when something better comes along */
/* See also wine/dlls/winex11.drv/xfont.c */

static struct FontInfo {
	const char *font_name;
	const char *font_substitute_name;
	int override_codepage;
} const font_info[] = {
        { "Times New Roman",        "Times",          -1 },
        { "Times New Roman CYR",    "Times",          1251 },
        { "Times New Roman Greek",  "Times",          1253 },
        { "Times New Roman Tur",    "Times",          1254 },
        { "Times New Roman Baltic", "Times",          1257 },
        { "Tms Rmn",                "Times",          -1 },
        { "Arial",                  "Sans",           -1 },
        { "Arial CYR",              "Sans",           1251 },
        { "Arial Greek",            "Sans",           1253 },
        { "Arial Tur",              "Sans",           1254 },
        { "Arial Baltic",           "Sans",           1257 },
        { "Albany",                 "Sans",           -1 },
        { "Helvetica",              "Sans",           -1 },
        { "Courier New",            "Courier",        -1 },
        { "Courier New CYR",        "Courier",        1251 },
        { "Courier New Greek",      "Courier",        1253 },
        { "Courier New Tur",        "Courier",        1254 },
        { "Courier New Baltic",     "Courier",        1257 },
        { "ＭＳ Ｐゴシック",        "Kochi Gothic",   -1 },
        { "ＭＳ ゴシック",          "Kochi Gothic",   -1 },
        { "ゴシック",               "Kochi Gothic",   -1 },
        { "MS UI Gothic",           "Kochi Gothic",   -1 },
        { "ＭＳ Ｐ明朝",            "Kochi Mincho",   -1 },
        { "ＭＳ 明朝",              "Kochi Mincho",   -1 },
        { "明朝",                   "Kochi Mincho",   -1 },
	{ "GulimChe",               NULL,             949 }
};

static const struct FontInfo *
find_font (const char *font_name)
{
	unsigned ui;

	if (!font_name)
		return NULL;

	for (ui = 0; ui < G_N_ELEMENTS (font_info); ui++) {
		if (!g_ascii_strcasecmp (font_info[ui].font_name, font_name))
			return font_info + ui;
	}
	return NULL;
}

/**
 * gnm_font_override_codepage:
 * @font_name: (nullable): The win32 font name
 *
 * Returns: a codepage for the named Win32 font, or -1 if no such codepage
 * is known.
 */
int
gnm_font_override_codepage (gchar const *font_name)
{
	const struct FontInfo *fi = find_font (font_name);
	return fi ? fi->override_codepage : -1;
}


/*
 * get_substitute_font:
 * @font_name: The font name
 *
 * Tries to find a gnome font which matches the Excel font.
 *
 * Returns: (nullable): the name of the substitute font if found.
 */
static gchar const *
get_substitute_font (gchar const *font_name)
{
	const struct FontInfo *fi = find_font (font_name);
	return fi ? fi->font_substitute_name : NULL;
}

/*
 * Generic font families whose actual appearance depends on the machine's
 * font configuration.  For the purposes of rendering and measuring sheet
 * cells we pin them to a specific font so that cell metrics -- and thus
 * column widths, row heights, and text layout -- are less machine
 * dependent.
 *
 * This is purely a rendering matter: the font name stored in styles, shown
 * to the user, and written to files is unchanged.  The gui (menus, dialogs,
 * etc.) does not use GnmFont and is not affected.
 *
 * All spellings that fontconfig treats as the same generic family are
 * listed; matching is case-insensitive.  Concrete names such as Arial or
 * Times New Roman are left alone: fontconfig's metric aliases already
 * render those consistently where the Liberation fonts are installed.
 * "System-ui" is deliberately not mapped: choosing it asks for the
 * desktop's own font.
 */
static const struct {
	const char *family;
	const char *render_family;
} font_render_map[] = {
	{ "Sans",       "Liberation Sans" },
	{ "Sans Serif", "Liberation Sans" },
	{ "Sans-Serif", "Liberation Sans" },
	{ "Serif",      "Liberation Serif" },
	{ "Monospace",  "Liberation Mono" },
	{ "Mono",       "Liberation Mono" }
};

/**
 * gnm_font_render_family:
 * @family: (nullable): a font family name as found in a style
 *
 * Returns: (nullable) (transfer none): the font family that should be used
 * when rendering or measuring sheet cells in @family.  That is @family
 * itself unless @family is one of the generic families we map to a
 * specific font.
 */
char const *
gnm_font_render_family (char const *family)
{
	unsigned ui;

	if (!family)
		return NULL;

	for (ui = 0; ui < G_N_ELEMENTS (font_render_map); ui++)
		if (!g_ascii_strcasecmp (font_render_map[ui].family, family))
			return font_render_map[ui].render_family;

	return family;
}

static gboolean
cb_map_attr_family (PangoAttribute *attr, G_GNUC_UNUSED gpointer user)
{
	switch (attr->klass->type) {
	case PANGO_ATTR_FAMILY: {
		PangoAttrString *sattr = (PangoAttrString *)attr;
		char const *rf = gnm_font_render_family (sattr->value);
		if (rf != sattr->value) {
			g_free (sattr->value);
			sattr->value = g_strdup (rf);
		}
		break;
	}
	case PANGO_ATTR_FONT_DESC: {
		PangoFontDescription *desc = ((PangoAttrFontDesc *)attr)->desc;
		char const *f = pango_font_description_get_family (desc);
		char const *rf = gnm_font_render_family (f);
		if (rf != f)
			pango_font_description_set_family (desc, rf);
		break;
	}
	default:
		break;
	}

	return FALSE; /* Keep everything.  */
}

/**
 * gnm_font_map_attr_list:
 * @attrs: (transfer none): a #PangoAttrList that is not shared with anyone
 * else
 *
 * Changes, in place, any font family in @attrs to the family that should
 * be used for rendering sheet cells.  See gnm_font_render_family.
 *
 * This is meant for attribute lists that are about to be used for
 * rendering; the result should not be stored in styles or files.
 */
void
gnm_font_map_attr_list (PangoAttrList *attrs)
{
	PangoAttrList *removed;

	g_return_if_fail (attrs != NULL);

	removed = pango_attr_list_filter (attrs, cb_map_attr_family, NULL);
	if (removed)
		pango_attr_list_unref (removed);
}

static GnmFont *
style_font_new_simple (PangoContext *context,
		       char const *font_name, double size_pts,
		       gboolean bold, gboolean italic)
{
	GnmFont *font;
	GnmFont key;

	if (font_name == NULL) {
		g_warning ("font_name == NULL, using %s", GNM_DEFAULT_FONT);
		font_name = GNM_DEFAULT_FONT;
	}
	if (size_pts <= 0) {
		g_warning ("font_size <= 0, using %f", GNM_DEFAULT_FONT_SIZE);
		size_pts = GNM_DEFAULT_FONT_SIZE;
	}

	/* This cast does not mean we will change the name.  */
	key.font_name = (char *)font_name;
	key.size_pts  = size_pts;
	key.is_bold   = bold;
	key.is_italic = italic;
	key.context   = context;

	font = (GnmFont *) g_hash_table_lookup (style_font_hash, &key);
	if (font == NULL) {
		PangoFontDescription *desc;
		PangoFont *pango_font;

		if (g_hash_table_lookup (style_font_negative_hash, &key))
			return NULL;

		font = g_object_new (GNM_FONT_TYPE, NULL);
		font->font_name = g_strdup (font_name);
		font->size_pts  = size_pts;
		font->is_bold   = bold;
		font->is_italic = italic;
		font->context = g_object_ref (context);

		desc = pango_font_description_new ();

		/*
		 * Note: font->font_name keeps the requested name; only the
		 * description we render with is mapped.
		 */
		pango_font_description_set_family
			(desc, gnm_font_render_family (font_name));
		pango_font_description_set_weight (desc,
			bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
		pango_font_description_set_style (desc,
			italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
		pango_font_description_set_size (desc, size_pts * PANGO_SCALE);

		pango_font = pango_context_load_font (context, desc);
		if (pango_font == NULL) {
			/* if we fail, try to be smart and map to something similar */
			char const *sub = get_substitute_font (font_name);
			if (sub != NULL) {
				pango_font_description_set_family (desc, sub);
				pango_font = pango_context_load_font (context,
								      desc);
			}

			if (pango_font == NULL) {
				pango_font_description_free (desc);
				g_hash_table_insert (style_font_negative_hash,
						     font, font);
				return NULL;
			}
		}

		if (pango_font)
			g_object_unref (pango_font);

		font->go.font = go_font_new_by_desc (desc);
		font->go.metrics = go_font_metrics_new (context, font->go.font);
		g_hash_table_insert (style_font_hash, font, font);
		g_object_ref (font);
	} else
		g_object_ref (font);

	return font;
}

/**
 * gnm_font_new:
 * @context: #PangoContext
 * @font_name: The font name
 * @size_pts: font size in points
 * @bold: whether the font should be bold
 * @italic: whether the font should be italic
 *
 * Returns: (transfer full): a new #GnmFont.
 **/
GnmFont *
gnm_font_new (PangoContext *context,
	      char const *font_name, double size_pts,
	      gboolean bold, gboolean italic)
{
	GnmFont *font;

	g_return_val_if_fail (font_name != NULL, NULL);
	g_return_val_if_fail (size_pts > 0, NULL);

	font = style_font_new_simple (context, font_name, size_pts,
				      bold, italic);
	if (font) return font;

	font_name = gnumeric_default_font_name;
	font = style_font_new_simple (context, font_name, size_pts,
				      bold, italic);
	if (font) return font;

	size_pts = gnumeric_default_font_size;
	font = style_font_new_simple (context, font_name, size_pts,
				      bold, italic);
	if (font) return font;

	bold = FALSE;
	font = style_font_new_simple (context, font_name, size_pts,
				      bold, italic);
	if (font) return font;

	italic = FALSE;
	font = style_font_new_simple (context, font_name, size_pts,
				      bold, italic);
	if (font) return font;

	/*
	 * This should not be possible to reach as we have reverted all the way
	 * back to the default font.
	 */
	g_assert_not_reached ();
	abort ();
}

/**
 * gnm_font_equal:
 * @v: first #GnmFont
 * @v2: second #GnmFont
 *
 * Returns: %TRUE if @v and @v2 are equal.
 **/
gboolean
gnm_font_equal (gconstpointer v, gconstpointer v2)
{
	GnmFont const *k1 = (GnmFont const *) v;
	GnmFont const *k2 = (GnmFont const *) v2;

	return (k1->size_pts == k2->size_pts &&
		k1->is_bold == k2->is_bold &&
		k1->is_italic == k2->is_italic &&
		k1->context == k2->context &&
		strcmp (k1->font_name, k2->font_name) == 0);
}

/**
 * gnm_font_hash:
 * @v: #GnmFont
 *
 * Returns: a hash value for @v.
 **/
guint
gnm_font_hash (gconstpointer v)
{
	GnmFont const *k = (GnmFont const *) v;
	return (guint)k->size_pts ^
		g_str_hash (k->font_name) ^
		(k->is_bold ? 0x33333333 : 0) ^
		(k->is_italic ? 0xcccccccc : 0) ^
		GPOINTER_TO_UINT (k->context);
}

/**
 * gnm_align_h_get_type:
 *
 * Returns: the GType for GnmHAlign.
 **/
GType
gnm_align_h_get_type (void)
{
	static GType etype = 0;
	if (etype == 0) {
		static GEnumValue const values[] = {
			{GNM_HALIGN_GENERAL, "GNM_HALIGN_GENERAL", "general"},
			{GNM_HALIGN_LEFT, "GNM_HALIGN_LEFT", "left"},
			{GNM_HALIGN_RIGHT, "GNM_HALIGN_RIGHT", "right"},
			{GNM_HALIGN_CENTER, "GNM_HALIGN_CENTER", "center"},
			{GNM_HALIGN_FILL, "GNM_HALIGN_FILL", "fill"},
			{GNM_HALIGN_JUSTIFY, "GNM_HALIGN_JUSTIFY", "justify"},
			{GNM_HALIGN_CENTER_ACROSS_SELECTION,
			 "GNM_HALIGN_CENTER_ACROSS_SELECTION",
			 "across-selection"},
			{GNM_HALIGN_DISTRIBUTED,
			 "GNM_HALIGN_DISTRIBUTED", "distributed"},
			{ 0, NULL, NULL }
		};
		etype = g_enum_register_static ("GnmHAlign",
						values);
	}
	return etype;
}

/**
 * gnm_align_v_get_type:
 *
 * Returns: the GType for GnmVAlign.
 **/
GType
gnm_align_v_get_type (void)
{
	static GType etype = 0;
	if (etype == 0) {
		static GEnumValue const values[] = {
			{GNM_VALIGN_TOP, "GNM_VALIGN_TOP", "top"},
			{GNM_VALIGN_BOTTOM, "GNM_VALIGN_BOTTOM", "bottom"},
			{GNM_VALIGN_CENTER, "GNM_VALIGN_CENTER", "center"},
			{GNM_VALIGN_JUSTIFY, "GNM_VALIGN_JUSTIFY", "justify"},
			{GNM_VALIGN_DISTRIBUTED,
			 "GNM_VALIGN_DISTRIBUTED", "distributed"},
			{ 0, NULL, NULL }
		};
		etype = g_enum_register_static ("GnmVAlign",
						values);
	}
	return etype;
}



static PangoFontMap *fontmap;
static PangoContext *context;

/**
 * gnm_pango_context_get:
 *
 * Simple wrapper to handle windowless operation
 * Returns: (transfer full):
 **/
PangoContext *
gnm_pango_context_get (void)
{
	if (!context) {
		GdkScreen *screen = gdk_screen_get_default ();

		if (screen != NULL) {
			context = gdk_pango_context_get_for_screen (screen);
		} else {
			if (!fontmap)
				fontmap = pango_cairo_font_map_new ();
			pango_cairo_font_map_set_resolution (PANGO_CAIRO_FONT_MAP (fontmap), 96);
			context = pango_font_map_create_context (PANGO_FONT_MAP (fontmap));
		}

		// Glyph metrics must not be rounded according to the
		// desktop's hinting settings, or cell metrics would depend
		// on them.  This is what GtkPrintContext does too, so it
		// also makes screen and print metrics agree.  The other
		// font options (antialiasing etc.) are left as they are.
		const cairo_font_options_t *current =
			pango_cairo_context_get_font_options (context);
		cairo_font_options_t *options = current
			? cairo_font_options_copy (current)
			: cairo_font_options_create ();
		cairo_font_options_set_hint_metrics (options,
						     CAIRO_HINT_METRICS_OFF);
		pango_cairo_context_set_font_options (context, options);
		cairo_font_options_destroy (options);

		// A display's resolution is often a rounded-off derivative
		// of its physical size: a server told to run at 96 dpi
		// reports whole millimetres, which implies something like
		// 95.976.  Sizes in points convert to pixels with this
		// resolution, so such noise would make saved sizes depend
		// on the machine.  Snap nominally integer resolutions.
		double dpi = gnm_pango_context_get_resolution (context);
		double snapped = round (dpi);
		if (fabs (dpi - snapped) < 0.25)
			pango_cairo_context_set_resolution (context, snapped);

		pango_context_set_language (context, gtk_get_default_language ());
		pango_context_set_base_dir (context, PANGO_DIRECTION_LTR);
	}

	return g_object_ref (context);
}

/**
 * gnm_pango_context_get_resolution:
 * @context: a #PangoContext from a cairo font map
 *
 * Returns: the resolution, in dots per inch, that text in @context is
 * rendered at.
 */
double
gnm_pango_context_get_resolution (PangoContext *context)
{
	double res = pango_cairo_context_get_resolution (context);

	if (res <= 0) {
		/* Not set on the context; then the font map's applies.  */
		PangoFontMap *fm = pango_context_get_font_map (context);
		if (PANGO_IS_CAIRO_FONT_MAP (fm))
			res = pango_cairo_font_map_get_resolution (PANGO_CAIRO_FONT_MAP (fm));
	}

	return res > 0 ? res : 96.;
}

/**
 * gnm_legacy_pixels_per_pt:
 *
 * Gnumeric 1.12.60 to 1.12.62 converted column and row sizes from points
 * to pixels with a scale derived from the line height of the default font,
 * as rendered on the machine at hand.  This recomputes that scale for this
 * machine: the font is not mapped (see gnm_font_render_family) and the
 * desktop's hinting applies.
 *
 * This is only for interpreting files written by those versions.
 *
 * Returns: the 1.12.60 to 1.12.62 pixels-per-point scale on this machine.
 */
double
gnm_legacy_pixels_per_pt (void)
{
	static double ppt = -1;

	if (ppt < 0) {
		GdkScreen *screen = gdk_screen_get_default ();
		PangoContext *ctx;
		PangoFontDescription *desc;
		PangoLayout *layout;
		int h;

		/* The contexts gnm_pango_context_get used to return.  */
		if (screen != NULL)
			ctx = gdk_pango_context_get_for_screen (screen);
		else {
			ctx = pango_font_map_create_context
				(pango_cairo_font_map_get_default ());
			pango_cairo_context_set_resolution (ctx, 96);
		}

		desc = pango_font_description_new ();
		pango_font_description_set_family
			(desc, gnm_conf_get_core_defaultfont_name ());
		pango_font_description_set_size
			(desc, gnm_conf_get_core_defaultfont_size () * PANGO_SCALE);
		pango_font_description_set_weight
			(desc, gnm_conf_get_core_defaultfont_bold ()
			 ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
		pango_font_description_set_style
			(desc, gnm_conf_get_core_defaultfont_italic ()
			 ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);

		/* As gnm_style_get_pango_height and gnm_sheet_constructed did.  */
		layout = pango_layout_new (ctx);
		pango_layout_set_font_description (layout, desc);
		pango_layout_set_text (layout, "+1.23456789E-01", -1);
		pango_layout_get_pixel_size (layout, NULL, &h);
		ppt = (h + 1) / 12.75;	/* Grid line; default row height.  */

		g_object_unref (layout);
		pango_font_description_free (desc);
		g_object_unref (ctx);
	}

	return ppt;
}

/**
 * gnm_font_init_: (skip)
 */
void
gnm_font_init_ (void)
{
	PangoContext *context;
	GnmFont *gnumeric_default_font = NULL;
	double pts_scale = 72. / gnm_app_display_dpi_get (TRUE);

	style_font_hash		 = g_hash_table_new_full (
		gnm_font_hash, gnm_font_equal, (GDestroyNotify) g_object_unref, NULL);
	style_font_negative_hash = g_hash_table_new_full (
		gnm_font_hash, gnm_font_equal, (GDestroyNotify) g_object_unref, NULL);

	gnumeric_default_font_name = g_strdup (gnm_conf_get_core_defaultfont_name ());
	gnumeric_default_font_size = gnm_conf_get_core_defaultfont_size ();

	context = gnm_pango_context_get ();
	if (gnumeric_default_font_name && gnumeric_default_font_size >= 1)
		gnumeric_default_font = style_font_new_simple (context,
			gnumeric_default_font_name, gnumeric_default_font_size,
			FALSE, FALSE);
	if (gnumeric_default_font == NULL) {
		g_warning ("Configured default font '%s %f' not available, trying fallback...",
			   gnumeric_default_font_name, gnumeric_default_font_size);
		gnumeric_default_font = style_font_new_simple (context,
			GNM_DEFAULT_FONT, GNM_DEFAULT_FONT_SIZE, FALSE, FALSE);
		if (gnumeric_default_font != NULL) {
			g_free (gnumeric_default_font_name);
			gnumeric_default_font_name = g_strdup (GNM_DEFAULT_FONT);
			gnumeric_default_font_size = GNM_DEFAULT_FONT_SIZE;
		} else {
			g_warning ("Fallback font '%s %f' not available, trying 'fixed'...",
				   GNM_DEFAULT_FONT, GNM_DEFAULT_FONT_SIZE);
			gnumeric_default_font = style_font_new_simple (context,
				"fixed", 10, FALSE, FALSE);
			if (gnumeric_default_font != NULL) {
				g_free (gnumeric_default_font_name);
				gnumeric_default_font_name = g_strdup ("fixed");
				gnumeric_default_font_size = 10;
			} else {
				g_warning ("Even 'fixed 10' failed ??  We're going to exit now,"
					   "there is something wrong with your font configuration");
				exit (1);
			}
		}
	}

	gnm_font_default_width = pts_scale *
		PANGO_PIXELS (gnumeric_default_font->go.metrics->avg_digit_width);
	g_object_unref (gnumeric_default_font);
	g_object_unref (context);
}

/**
 * gnm_font_shutdown_: (skip)
 *
 * Release all resources allocated by gnm_font_init_.
 **/
void
gnm_font_shutdown_ (void)
{
	g_free (gnumeric_default_font_name);
	gnumeric_default_font_name = NULL;

	g_hash_table_destroy (style_font_hash);
	style_font_hash = NULL;

	g_hash_table_destroy (style_font_negative_hash);
	style_font_negative_hash = NULL;

	if (context) {
		g_object_unref (context);
		context = NULL;
	}

	if (fontmap) {
		/* Do this late -- see bugs 558100 and 558254.  */
		/* and not at all on win32, where the life cycle is different */
#ifndef	G_OS_WIN32
		g_object_unref (fontmap);
#endif
		fontmap = NULL;
	}

}

/**
 * gnm_style_required_spanflags:
 * @style: the style
 *
 * What changes are required after applying the supplied style.
 *
 * Returns: the #GnmSpanCalcFlags required after applying @style.
 **/
GnmSpanCalcFlags
gnm_style_required_spanflags (GnmStyle const *style)
{
	GnmSpanCalcFlags res = GNM_SPANCALC_SIMPLE;

	if (gnm_style_is_element_set (style, MSTYLE_CONDITIONS))
		/* Note that style->cond_styles may not be set yet */
		/* More importantly, even if the conditions are empty we */
		/* have to rerender everything since we do not know what changed. */
		res |= GNM_SPANCALC_RE_RENDER | GNM_SPANCALC_RESIZE | GNM_SPANCALC_ROW_HEIGHT;
	else {
		gboolean const row_height =
			gnm_style_is_element_set (style, MSTYLE_FONT_SIZE) ||
			gnm_style_is_element_set (style, MSTYLE_WRAP_TEXT) ||
			gnm_style_is_element_set (style, MSTYLE_ROTATION) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_SCRIPT);
		gboolean const size_change = row_height ||
			gnm_style_is_element_set (style, MSTYLE_FONT_NAME) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_BOLD) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_ITALIC);
		gboolean const format_change =
			gnm_style_is_element_set (style, MSTYLE_FORMAT) ||
			gnm_style_is_element_set (style, MSTYLE_INDENT) ||
			gnm_style_is_element_set (style, MSTYLE_ALIGN_H) ||
			gnm_style_is_element_set (style, MSTYLE_ALIGN_V) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_STRIKETHROUGH) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_UNDERLINE) ||
			gnm_style_is_element_set (style, MSTYLE_FONT_COLOR);

		if (row_height)
			res |= GNM_SPANCALC_ROW_HEIGHT;
		if (format_change || size_change)
			res |= GNM_SPANCALC_RE_RENDER | GNM_SPANCALC_RESIZE;
	}
	return res;
}

/**
 * gnm_style_default_halign:
 * @style: the #GnmStyle providing the explicit alignment
 * @c: the #GnmCell whose value determines general alignment
 *
 * Select the appropriate horizontal alignment depending on the style and cell
 * value.
 *
 * Returns: the #GnmHAlign to use for @c.
 */
GnmHAlign
gnm_style_default_halign (GnmStyle const *style, GnmCell const *c)
{
	GnmHAlign align = gnm_style_get_align_h (style);
	GnmValue *v;

	if (align != GNM_HALIGN_GENERAL)
		return align;
	g_return_val_if_fail (c != NULL, GNM_HALIGN_RIGHT);

	if (c->base.sheet && c->base.sheet->display_formulas &&
	    gnm_cell_has_expr (c))
		return GNM_HALIGN_LEFT;

	for (v = c->value; v != NULL ; )
		switch (v->v_any.type) {
		case VALUE_BOOLEAN:
		case VALUE_ERROR:
			return GNM_HALIGN_CENTER;

		case VALUE_FLOAT: {
			double a = gnm_style_get_rotation (style);
			if (a > 0 && a < 180)
				return GNM_HALIGN_LEFT;
			return GNM_HALIGN_RIGHT;
		}

		case VALUE_ARRAY:
			/* Tail recurse into the array */
			if (v->v_array.x > 0 && v->v_array.y > 0) {
				v = v->v_array.vals[0][0];
				continue;
			}

		default:
			if (gnm_style_get_rotation (style) > 180)
				return GNM_HALIGN_RIGHT;
			return GNM_HALIGN_LEFT;
		}
	return GNM_HALIGN_RIGHT;
}

/**
 * gnm_translate_underline_to_pango:
 * @ul: #GnmUnderline
 *
 * Returns: the #PangoUnderline corresponding to @ul.
 **/
PangoUnderline
gnm_translate_underline_to_pango (GnmUnderline ul)
{
	g_return_val_if_fail (ul >= UNDERLINE_NONE, PANGO_UNDERLINE_NONE);
	g_return_val_if_fail (ul <= UNDERLINE_DOUBLE_LOW, PANGO_UNDERLINE_NONE);

	switch (ul) {
	case UNDERLINE_SINGLE:
		return PANGO_UNDERLINE_SINGLE;
	case UNDERLINE_DOUBLE:
	case UNDERLINE_DOUBLE_LOW:
		return PANGO_UNDERLINE_DOUBLE;
	case UNDERLINE_SINGLE_LOW:
		return PANGO_UNDERLINE_LOW;
	case UNDERLINE_NONE:
	default:
		return PANGO_UNDERLINE_NONE;
	}
}

/**
 * gnm_translate_underline_from_pango:
 * @pul: #PangoUnderline
 *
 * Returns: the #GnmUnderline corresponding to @pul.
 **/
GnmUnderline
gnm_translate_underline_from_pango (PangoUnderline pul)
{
	g_return_val_if_fail (pul >= PANGO_UNDERLINE_NONE, UNDERLINE_NONE);
	g_return_val_if_fail (pul <= PANGO_UNDERLINE_ERROR, UNDERLINE_NONE);

	switch (pul) {
	case PANGO_UNDERLINE_SINGLE:
		return UNDERLINE_SINGLE;
	case PANGO_UNDERLINE_DOUBLE:
		return UNDERLINE_DOUBLE;
	case PANGO_UNDERLINE_LOW:
		return UNDERLINE_SINGLE_LOW;
	case PANGO_UNDERLINE_ERROR:
		/* What?  */
	case PANGO_UNDERLINE_NONE:
	default:
		return UNDERLINE_NONE;
	}

}
