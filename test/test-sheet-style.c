/*
 * test-sheet-style.c: Tests for the styles of a whole sheet (sheet-style.c),
 * in particular under row/column insert/delete and sheet resize.
 *
 * Copyright (C) 2026 Morten Welinder
 *
 * The tests use the GLib test framework and register under /sheet-style/.
 *
 * Most tests keep a "model" next to the sheet: a plain array holding the
 * style we expect in every cell.  Styles are told apart by their indent,
 * the "tag", with tag 0 being the sheet's default style.  After each
 * operation the whole sheet is compared to the model.
 *
 * Rows and columns are treated alike through the "is_cols" flag.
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
#include <style-conditions.h>
#include <validation.h>
#include <expr.h>
#include <hlink.h>
#include <parse-util.h>
#include <ranges.h>
#include <sheet.h>
#include <sheet-style.h>
#include <workbook.h>
#include <gnumeric-conf.h>

#include <string.h>

// The smallest sheet we can have; small enough to check every cell.
#define COLS GNM_MIN_COLS
#define ROWS GNM_MIN_ROWS
#define N_TAGS 8

typedef struct {
	Workbook *wb;
	Sheet *sheet;
	int cols, rows;
	guint8 *tags;		// The model, row by row.
} Fixture;

#define TAG(f_,c_,r_) ((f_)->tags[(size_t)(r_) * (f_)->cols + (c_)])

static Fixture *
fixture_new_sized (int cols, int rows)
{
	Fixture *f = g_new0 (Fixture, 1);

	f->wb = workbook_new ();
	f->sheet = workbook_sheet_add (f->wb, -1, cols, rows);
	f->cols = cols;
	f->rows = rows;
	f->tags = g_new0 (guint8, (size_t)cols * rows);

	return f;
}

static Fixture *
fixture_new (void)
{
	return fixture_new_sized (COLS, ROWS);
}

static void
fixture_free (Fixture *f)
{
	g_object_unref (f->wb);
	g_free (f->tags);
	g_free (f);
}

// -------------------------------------------------------------------------

static void
model_paint (Fixture *f, int c0, int r0, int c1, int r1, int tag)
{
	int c, r;

	for (r = r0; r <= r1; r++)
		for (c = c0; c <= c1; c++)
			TAG (f, c, r) = tag;
}

// Apply a tag to both the sheet and the model.
static void
paint (Fixture *f, int c0, int r0, int c1, int r1, int tag)
{
	GnmStyle *style = gnm_style_new ();
	GnmRange r;

	gnm_style_set_indent (style, tag);
	range_init (&r, c0, r0, c1, r1);
	sheet_style_apply_range (f->sheet, &r, style);
	model_paint (f, c0, r0, c1, r1, tag);
}

// A few blocks placed so that they touch the edges and each other.
static void
paint_pattern (Fixture *f)
{
	int C = f->cols, R = f->rows;

	paint (f, 0, 0, 2, 2, 1);			// Top-left corner
	paint (f, 10, 10, 20, 30, 2);			// Interior block
	paint (f, 21, 10, 21, 30, 3);			// Its right neighbour
	paint (f, 10, 31, 20, 31, 4);			// Its lower neighbour
	paint (f, C - 3, R - 3, C - 1, R - 1, 5);	// Bottom-right corner
	paint (f, 0, 50, C - 1, 50, 6);			// A full row
	paint (f, 50, 0, 50, R - 1, 7);			// A full column
}

static void
model_insdel (Fixture *f, gboolean is_cols, gboolean is_insert,
	      int pos, int count)
{
	int const n = is_cols ? f->cols : f->rows;
	int const m = is_cols ? f->rows : f->cols;
	guint8 *line = g_new (guint8, n);
	int i, j;

	count = MIN (count, is_insert ? n : n - pos);

	for (j = 0; j < m; j++) {
#define AT(i_) (*(is_cols ? &TAG (f, (i_), j) : &TAG (f, j, (i_))))
		for (i = 0; i < n; i++)
			line[i] = AT (i);
		for (i = pos; i < n; i++) {
			if (!is_insert)
				// Vacated cells at the end become default.
				AT (i) = i + count < n ? line[i + count] : 0;
			else if (i < pos + count)
				// New cells copy the preceding column/row.
				AT (i) = line[MAX (pos - 1, 0)];
			else
				AT (i) = line[i - count];
		}
#undef AT
	}

	g_free (line);
}

static void
insdel (Fixture *f, gboolean is_cols, gboolean is_insert, int pos, int count,
	GOUndo **pundo)
{
	gboolean err;

	if (is_cols)
		err = (is_insert ? sheet_insert_cols : sheet_delete_cols)
			(f->sheet, pos, count, pundo, NULL);
	else
		err = (is_insert ? sheet_insert_rows : sheet_delete_rows)
			(f->sheet, pos, count, pundo, NULL);
	g_assert_false (err);
	model_insdel (f, is_cols, is_insert, pos, count);
}

// -------------------------------------------------------------------------

typedef struct {
	int count[N_TAGS];
} StyleCensus;

static void
cb_census (gpointer data, gpointer user)
{
	StyleCensus *census = user;
	int tag = gnm_style_get_indent (data);

	g_assert_cmpint (tag, <, N_TAGS);
	census->count[tag]++;
}

// Check that the sheet matches the model, and that the various ways of
// querying styles agree with each other.
static void
check_sheet (Fixture *f)
{
	Sheet *sheet = f->sheet;
	GnmStyle *templates[N_TAGS];
	GnmStyle const *seen[N_TAGS];
	GnmStyle *dflt = sheet_style_default (sheet);
	gboolean used[N_TAGS] = { TRUE };	// Default is always present
	StyleCensus census = { { 0 } };
	GnmStyleList *list, *l;
	guint8 *covered;
	int c, r, t;
	guint64 area = 0;

	g_assert_cmpint (gnm_sheet_get_max_cols (sheet), ==, f->cols);
	g_assert_cmpint (gnm_sheet_get_max_rows (sheet), ==, f->rows);

	for (t = 0; t < N_TAGS; t++) {
		templates[t] = gnm_style_dup (dflt);
		gnm_style_set_indent (templates[t], t);
		seen[t] = NULL;
	}

	// Every cell, looked up one at a time.
	for (r = 0; r < f->rows; r++) {
		for (c = 0; c < f->cols; c++) {
			GnmStyle const *st = sheet_style_get (sheet, c, r);
			t = TAG (f, c, r);
			if (st == seen[t])
				continue;
			if (gnm_style_get_indent (st) != t)
				g_error ("At %s: expected tag %d, got %d",
					 cell_coord_name (c, r), t,
					 gnm_style_get_indent (st));
			g_assert_true (gnm_style_equal (st, templates[t]));
			// Equal styles are shared.
			g_assert_null (seen[t]);
			seen[t] = st;
			used[t] = TRUE;
		}
	}

	// Whole rows at a time.
	for (r = 0; r < f->rows; r += (f->rows > 1024 ? 97 : 1)) {
		GnmStyle **row = sheet_style_get_row2 (sheet, r);
		for (c = 0; c < f->cols; c++)
			g_assert_true (row[c] == sheet_style_get (sheet, c, r));
		g_free (row);
	}

	// The region list must tile the sheet exactly.
	covered = g_new0 (guint8, (size_t)f->cols * f->rows);
	list = sheet_style_get_range (sheet, NULL);
	for (l = list; l; l = l->next) {
		GnmStyleRegion const *sr = l->data;
		g_assert_cmpint (sr->range.end.col, <, f->cols);
		g_assert_cmpint (sr->range.end.row, <, f->rows);
		t = gnm_style_get_indent (sr->style);
		for (r = sr->range.start.row; r <= sr->range.end.row; r++) {
			for (c = sr->range.start.col; c <= sr->range.end.col; c++) {
				size_t i = (size_t)r * f->cols + c;
				g_assert_false (covered[i]);
				covered[i] = 1;
				g_assert_cmpint (f->tags[i], ==, t);
				area++;
			}
		}
	}
	g_assert_cmpuint (area, ==, (guint64)f->cols * f->rows);
	sheet_style_list_free (list);
	g_free (covered);

	// The sheet holds each style in use once, and no left-overs.
	sheet_style_foreach (sheet, cb_census, &census);
	for (t = 0; t < N_TAGS; t++)
		g_assert_cmpint (census.count[t], ==, used[t] ? 1 : 0);

	for (t = 0; t < N_TAGS; t++)
		gnm_style_unref (templates[t]);
	gnm_style_unref (dflt);
}

// -------------------------------------------------------------------------

static void
test_apply (void)
{
	Fixture *f = fixture_new ();

	check_sheet (f);
	paint_pattern (f);
	check_sheet (f);

	// Overlapping application, then back to all default.
	paint (f, 5, 5, 60, 60, 3);
	check_sheet (f);
	paint (f, 0, 0, COLS - 1, ROWS - 1, 0);
	check_sheet (f);

	fixture_free (f);
}

static void
test_insert (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	int const n = is_cols ? COLS : ROWS;
	// Around the edges of the pattern and of the sheet.
	int const positions[] = { 0, 1, 3, 10, 11, 21, 22, 31, 32, 50, 51,
				  n - 3, n - 1 };
	int const counts[] = { 1, 2, 17 };
	unsigned i, j;

	for (i = 0; i < G_N_ELEMENTS (positions); i++) {
		for (j = 0; j < G_N_ELEMENTS (counts); j++) {
			Fixture *f;
			// Cannot insert more than there is room for.
			if (positions[i] + counts[j] > n)
				continue;
			f = fixture_new ();
			paint_pattern (f);
			insdel (f, is_cols, TRUE,
				positions[i], counts[j], NULL);
			check_sheet (f);
			fixture_free (f);
		}
	}
}

static void
test_delete (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	int const n = is_cols ? COLS : ROWS;
	int const positions[] = { 0, 2, 3, 10, 15, 20, 21, 31, 50, n - 3, n - 1 };
	int const counts[] = { 1, 2, 17, G_MAXINT };
	unsigned i, j;

	for (i = 0; i < G_N_ELEMENTS (positions); i++) {
		for (j = 0; j < G_N_ELEMENTS (counts); j++) {
			Fixture *f = fixture_new ();
			paint_pattern (f);
			insdel (f, is_cols, FALSE,
				positions[i], counts[j], NULL);
			check_sheet (f);
			fixture_free (f);
		}
	}
}

// Deleted styles must not remain, however much is deleted.
static void
test_delete_tail (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	int const n = is_cols ? COLS : ROWS;
	int const ops[][2] = {	// pos, count
		{ n - 1, 1 }, { 20, 100 }, { 64, 64 }, { 100, G_MAXINT }
	};
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (ops); i++) {
		Fixture *f = fixture_new ();
		GOUndo *undo = NULL;

		paint (f, 0, 0, COLS - 1, ROWS - 1, 1);
		insdel (f, is_cols, FALSE, ops[i][0], ops[i][1], &undo);
		check_sheet (f);

		go_undo_undo (undo);
		g_object_unref (undo);
		model_paint (f, 0, 0, COLS - 1, ROWS - 1, 1);
		check_sheet (f);

		fixture_free (f);
	}
}

// Explicit expectations, independent of the model code above.
static void
test_insdel_explicit (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	Fixture *f = fixture_new ();
#define IND(i_,j_) gnm_style_get_indent					\
	(sheet_style_get (f->sheet, is_cols ? (i_) : (j_), is_cols ? (j_) : (i_)))

	// One line across the whole other dimension, one short stripe.
	if (is_cols) {
		paint (f, 10, 0, 10, ROWS - 1, 1);
		paint (f, 0, 5, COLS - 1, 5, 2);
	} else {
		paint (f, 0, 10, COLS - 1, 10, 1);
		paint (f, 5, 0, 5, ROWS - 1, 2);
	}

	// Inserting after line 10 stretches it.
	insdel (f, is_cols, TRUE, 11, 3, NULL);
	g_assert_cmpint (IND (9, 0), ==, 0);
	g_assert_cmpint (IND (10, 0), ==, 1);
	g_assert_cmpint (IND (13, 0), ==, 1);
	g_assert_cmpint (IND (14, 0), ==, 0);

	// Inserting before line 10 moves it, without stretching it.
	insdel (f, is_cols, TRUE, 10, 2, NULL);
	g_assert_cmpint (IND (11, 0), ==, 0);
	g_assert_cmpint (IND (12, 0), ==, 1);
	g_assert_cmpint (IND (15, 0), ==, 1);

	// The crossing stripe is still complete.
	g_assert_cmpint (IND (0, 5), ==, 2);
	g_assert_cmpint (IND (13, 5), ==, 2);
	g_assert_cmpint (IND ((is_cols ? COLS : ROWS) - 1, 5), ==, 2);

	// Deleting across the styled block shrinks it.
	insdel (f, is_cols, FALSE, 13, 10, NULL);
	g_assert_cmpint (IND (12, 0), ==, 1);
	g_assert_cmpint (IND (13, 0), ==, 0);

	// Current behaviour: the cells that open up at the far end are
	// default, even though the rest of the crossing stripe is styled.
	g_assert_cmpint (IND ((is_cols ? COLS : ROWS) - 11, 5), ==, 2);
	g_assert_cmpint (IND ((is_cols ? COLS : ROWS) - 10, 5), ==, 0);
	g_assert_cmpint (IND ((is_cols ? COLS : ROWS) - 1, 5), ==, 0);

	check_sheet (f);
#undef IND
	fixture_free (f);
}

static void
test_insdel_undo (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	int const n = is_cols ? COLS : ROWS;
	int const ops[][3] = {	// is_insert, pos, count
		{ TRUE, 0, 2 }, { TRUE, 15, 7 }, { TRUE, 51, 1 },
		{ FALSE, 0, 3 }, { FALSE, 12, 30 }, { FALSE, 50, 1 },
		{ FALSE, 0, G_MAXINT }
	};
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (ops); i++) {
		Fixture *f = fixture_new ();
		GOUndo *undo = NULL;
		guint8 *before;

		paint_pattern (f);
		// Styles near the end are lost by inserting; undo must
		// bring them back.
		if (is_cols)
			paint (f, n - 2, 40, n - 1, 45, 3);
		else
			paint (f, 40, n - 2, 45, n - 1, 3);
		before = g_memdup2 (f->tags, (size_t)f->cols * f->rows);

		insdel (f, is_cols, ops[i][0], ops[i][1], ops[i][2], &undo);
		check_sheet (f);

		g_assert_nonnull (undo);
		go_undo_undo (undo);
		g_object_unref (undo);
		memcpy (f->tags, before, (size_t)f->cols * f->rows);
		check_sheet (f);

		g_free (before);
		fixture_free (f);
	}
}

static void
test_borders (gconstpointer data)
{
	gboolean is_cols = GPOINTER_TO_INT (data);
	Fixture *f = fixture_new ();
	GnmStyleElement side = is_cols ? MSTYLE_BORDER_LEFT : MSTYLE_BORDER_TOP;
	GnmStyle *style = gnm_style_new ();
	GnmBorder *thick;
	GnmRange r;
	int i;

	thick = gnm_style_border_fetch (GNM_STYLE_BORDER_THICK,
					gnm_color_new_black (),
					is_cols
					? GNM_STYLE_BORDER_VERTICAL
					: GNM_STYLE_BORDER_HORIZONTAL);
	gnm_style_set_border (style, side, thick);
	range_init (&r, 5, 5, 5, 5);
	sheet_style_apply_range (f->sheet, &r, style);

#define HAS(i_) (!gnm_style_border_is_blank (gnm_style_get_border	\
	(sheet_style_get (f->sheet, is_cols ? (i_) : 5, is_cols ? 5 : (i_)), side)))

	// The border moves with its cell...
	insdel (f, is_cols, TRUE, 2, 3, NULL);
	for (i = 0; i < 20; i++)
		g_assert_cmpint (HAS (i), ==, i == 8);

	// ... is copied when the cell is stretched ...
	insdel (f, is_cols, TRUE, 9, 2, NULL);
	for (i = 0; i < 20; i++)
		g_assert_cmpint (HAS (i), ==, i >= 8 && i <= 10);

	// ... and disappears with the cell.
	insdel (f, is_cols, FALSE, 8, 3, NULL);
	for (i = 0; i < 20; i++)
		g_assert_false (HAS (i));
#undef HAS

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Styles that contain expressions.

static GnmExprTop const *
parse (Sheet *sheet, char const *str)
{
	GnmParsePos pp;
	GnmExprTop const *texpr;

	parse_pos_init (&pp, sheet->workbook, sheet, 0, 0);
	texpr = gnm_expr_parse_str (str, &pp, GNM_EXPR_PARSE_DEFAULT,
				    NULL, NULL);
	g_assert_nonnull (texpr);
	return texpr;
}

static void
check_expr (Sheet *sheet, GnmExprTop const *texpr, char const *expected)
{
	GnmParsePos pp;
	GnmConventionsOut out;
	GString *s = g_string_new (NULL);

	parse_pos_init (&pp, sheet->workbook, sheet, 0, 0);
	g_assert_nonnull (texpr);
	out.accum = s;
	out.pp = &pp;
	out.convs = gnm_conventions_default;
	gnm_expr_top_as_gstring (texpr, &out);
	g_assert_cmpstr (s->str, ==, expected);
	g_string_free (s, TRUE);
}

// Give the cell a conditional format and a validation that both look at $J$10.
static void
add_expr_styles (Fixture *f, int col, int row)
{
	Sheet *sheet = f->sheet;
	GnmStyle *style = gnm_style_new ();
	GnmStyle *overlay = gnm_style_new ();
	GnmStyleConditions *sc = gnm_style_conditions_new (sheet);
	GnmStyleCond *cond = gnm_style_cond_new (GNM_STYLE_COND_CUSTOM, sheet);
	GnmExprTop const *texpr = parse (sheet, "$J$10>0");
	GnmValidation *v;

	gnm_style_set_font_bold (overlay, TRUE);
	gnm_style_cond_set_overlay (cond, overlay);
	gnm_style_unref (overlay);
	gnm_style_cond_set_expr (cond, texpr, 0);
	gnm_style_conditions_insert (sc, cond, -1);
	gnm_style_cond_free (cond);
	gnm_style_set_conditions (style, sc);

	gnm_expr_top_ref (texpr);
	v = gnm_validation_new (GNM_VALIDATION_STYLE_STOP,
				GNM_VALIDATION_TYPE_CUSTOM,
				GNM_VALIDATION_OP_NONE,
				sheet, "title", "message",
				texpr, NULL, TRUE, FALSE);
	gnm_style_set_validation (style, v);
	gnm_expr_top_unref (texpr);

	sheet_style_apply_pos (sheet, col, row, style);
}

static void
check_expr_styles (Fixture *f, int col, int row, char const *expected)
{
	GnmStyle const *style = sheet_style_get (f->sheet, col, row);
	GnmStyleConditions const *sc = gnm_style_get_conditions (style);
	GnmValidation const *v = gnm_style_get_validation (style);
	GPtrArray const *details;
	GnmStyleCond const *cond;

	g_assert_nonnull (sc);
	details = gnm_style_conditions_details (sc);
	g_assert_cmpuint (details->len, ==, 1);
	cond = g_ptr_array_index (details, 0);
	check_expr (f->sheet, gnm_style_cond_get_expr (cond, 0), expected);

	g_assert_nonnull (v);
	check_expr (f->sheet, v->deps[0].base.texpr, expected);
}

static void
test_expressions (void)
{
	Fixture *f = fixture_new ();
	GOUndo *undo = NULL;

	add_expr_styles (f, 1, 1);
	check_expr_styles (f, 1, 1, "$J$10>0");

	// The referenced cell moves; the styled cell does not.
	insdel (f, FALSE, TRUE, 5, 3, NULL);
	check_expr_styles (f, 1, 1, "$J$13>0");
	insdel (f, TRUE, TRUE, 5, 2, NULL);
	check_expr_styles (f, 1, 1, "$L$13>0");
	insdel (f, FALSE, FALSE, 4, 2, NULL);
	check_expr_styles (f, 1, 1, "$L$11>0");
	insdel (f, TRUE, FALSE, 4, 1, NULL);
	check_expr_styles (f, 1, 1, "$K$11>0");

	// The styled cell itself moves.
	insdel (f, TRUE, TRUE, 0, 2, NULL);
	insdel (f, FALSE, TRUE, 0, 4, NULL);
	check_expr_styles (f, 3, 5, "$M$15>0");

	// Deleting the referenced row invalidates the reference; undo
	// brings it back.
	insdel (f, FALSE, FALSE, 14, 1, &undo);
	check_expr_styles (f, 3, 5, "#REF!>0");
	go_undo_undo (undo);
	g_object_unref (undo);
	check_expr_styles (f, 3, 5, "$M$15>0");

	fixture_free (f);
}

// Changes to one sheet must leave another alone.
static void
test_other_sheet (void)
{
	Fixture *f = fixture_new ();
	Fixture other = *f;

	other.sheet = workbook_sheet_add (f->wb, -1, COLS, ROWS);
	other.tags = g_new0 (guint8, (size_t)COLS * ROWS);
	paint_pattern (f);
	paint_pattern (&other);

	insdel (f, TRUE, TRUE, 12, 5, NULL);
	insdel (f, FALSE, FALSE, 0, 40, NULL);
	check_sheet (f);
	check_sheet (&other);

	g_free (other.tags);
	fixture_free (f);
}

// -------------------------------------------------------------------------
// Resizing

static int
count_tag (Fixture *f, gboolean in_row, int line, int limit, int tag)
{
	int i, n = 0;

	for (i = 0; i < limit; i++)
		n += (in_row ? TAG (f, i, line) : TAG (f, line, i)) == tag;
	return n;
}

// The tag that new cells beyond a row (in_row) or column got.  It must be
// one of the most common ones; which one is unspecified in case of a tie.
static int
extension_tag (Fixture *f, gboolean in_row, int line, int limit, int actual)
{
	int t;

	for (t = 0; t < N_TAGS; t++)
		g_assert_cmpint (count_tag (f, in_row, line, limit, actual), >=,
				 count_tag (f, in_row, line, limit, t));
	return actual;
}

static void
resize (Fixture *f, int cols, int rows, GOUndo **pundo)
{
	Fixture old = *f;
	gboolean err = TRUE;
	GOUndo *undo;
	int c, r;
	int const kc = MIN (cols, old.cols), kr = MIN (rows, old.rows);
	int corner = 0;

	g_assert_true (gnm_sheet_valid_size (cols, rows));
	undo = gnm_sheet_resize (f->sheet, cols, rows, NULL, &err);
	g_assert_false (err);
	if (pundo)
		*pundo = undo;
	else if (undo)
		g_object_unref (undo);

	f->cols = cols;
	f->rows = rows;
	f->tags = g_new0 (guint8, (size_t)cols * rows);

	// The surviving area is unchanged.
	for (r = 0; r < kr; r++)
		for (c = 0; c < kc; c++)
			TAG (f, c, r) = TAG (&old, c, r);

	if (cols > old.cols) {
		for (r = 0; r < kr; r++) {
			int t = extension_tag
				(&old, TRUE, r, old.cols,
				 gnm_style_get_indent
				 (sheet_style_get (f->sheet, old.cols, r)));
			model_paint (f, old.cols, r, cols - 1, r, t);
		}
	}
	if (rows > old.rows) {
		for (c = 0; c < kc; c++) {
			int t = extension_tag
				(&old, FALSE, c, old.rows,
				 gnm_style_get_indent
				 (sheet_style_get (f->sheet, c, old.rows)));
			model_paint (f, c, old.rows, c, rows - 1, t);
		}
		if (cols > old.cols) {
			// The new corner follows the last old column.
			corner = TAG (f, old.cols - 1, old.rows);
			model_paint (f, old.cols, old.rows,
				     cols - 1, rows - 1, corner);
		}
	}

	g_free (old.tags);
}

static void
test_resize_grow (gconstpointer data)
{
	int what = GPOINTER_TO_INT (data);
	int cols = (what & 1) ? 2 * COLS : COLS;
	int rows = (what & 2) ? 2 * ROWS : ROWS;
	Fixture *f = fixture_new ();

	paint_pattern (f);
	resize (f, cols, rows, NULL);
	check_sheet (f);

	// Full rows, columns, and the corner block extend.
	if (what & 1) {
		g_assert_cmpint (TAG (f, cols - 1, 50), ==, 6);
		g_assert_cmpint (TAG (f, cols - 1, 0), ==, 0);
	}
	if (what & 2) {
		g_assert_cmpint (TAG (f, 50, rows - 1), ==, 7);
		g_assert_cmpint (TAG (f, 0, rows - 1), ==, 0);
	}

	// The sheet keeps working at its new size.
	paint (f, cols - 5, rows - 5, cols - 1, rows - 1, 2);
	insdel (f, TRUE, TRUE, COLS - 8, 5, NULL);
	insdel (f, FALSE, TRUE, ROWS - 8, 5, NULL);
	insdel (f, TRUE, FALSE, 1, 3, NULL);
	insdel (f, FALSE, FALSE, 1, 3, NULL);
	check_sheet (f);

	fixture_free (f);
}

// Extension uses the most common style, not the one at the edge.
static void
test_resize_most_common (void)
{
	Fixture *f = fixture_new ();

	paint (f, 0, 3, 99, 3, 1);	// Row 3: mostly 1, default edge
	paint (f, COLS - 1, 4, COLS - 1, 4, 2);	// Row 4: only the edge
	paint (f, 3, 0, 3, 99, 3);	// Column 3, likewise
	paint (f, 4, ROWS - 1, 4, ROWS - 1, 4);

	resize (f, 2 * COLS, 2 * ROWS, NULL);
	g_assert_cmpint (TAG (f, COLS, 3), ==, 1);
	g_assert_cmpint (TAG (f, 2 * COLS - 1, 3), ==, 1);
	g_assert_cmpint (TAG (f, COLS, 4), ==, 0);
	g_assert_cmpint (TAG (f, 3, ROWS), ==, 3);
	g_assert_cmpint (TAG (f, 3, 2 * ROWS - 1), ==, 3);
	g_assert_cmpint (TAG (f, 4, ROWS), ==, 0);
	check_sheet (f);

	fixture_free (f);
}

static void
test_resize_shrink (gconstpointer data)
{
	int what = GPOINTER_TO_INT (data);
	int cols = (what & 1) ? COLS : 2 * COLS;
	int rows = (what & 2) ? ROWS : 2 * ROWS;
	Fixture *f = fixture_new_sized (2 * COLS, 2 * ROWS);

	paint_pattern (f);
	// Something entirely outside and something straddling the boundary.
	paint (f, COLS + 10, ROWS + 10, COLS + 20, ROWS + 20, 1);
	paint (f, COLS - 4, ROWS - 4, COLS + 4, ROWS + 4, 2);
	resize (f, cols, rows, NULL);
	check_sheet (f);

	// Growing again must not resurrect what was cut off.
	resize (f, 2 * COLS, 2 * ROWS, NULL);
	check_sheet (f);
	if (what & 1)
		g_assert_cmpint (TAG (f, COLS + 15, 60), ==, 0);
	if (what == 3)
		g_assert_cmpint (TAG (f, COLS + 15, ROWS + 15),
				 ==, TAG (f, COLS - 1, ROWS));

	fixture_free (f);
}

// Sizes that change the depth of the internal tree.
static void
test_resize_large (void)
{
	Fixture *f = fixture_new ();

	paint_pattern (f);
	resize (f, GNM_MAX_COLS, ROWS, NULL);
	check_sheet (f);
	resize (f, COLS, 0x10000, NULL);
	check_sheet (f);
	resize (f, COLS, ROWS, NULL);
	check_sheet (f);

	fixture_free (f);
}

static void
test_resize_undo (void)
{
	int const sizes[][2] = {
		{ COLS, ROWS }, { 4 * COLS, 4 * ROWS },
		{ COLS, 4 * ROWS }, { 4 * COLS, ROWS }
	};
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++) {
		Fixture *f = fixture_new_sized (2 * COLS, 2 * ROWS);
		GOUndo *undo = NULL;
		guint8 *before;
		size_t len = (size_t)f->cols * f->rows;

		paint_pattern (f);
		paint (f, COLS - 4, ROWS - 4, COLS + 4, ROWS + 4, 2);
		before = g_memdup2 (f->tags, len);

		resize (f, sizes[i][0], sizes[i][1], &undo);
		check_sheet (f);

		g_assert_nonnull (undo);
		go_undo_undo (undo);
		g_object_unref (undo);
		f->cols = 2 * COLS;
		f->rows = 2 * ROWS;
		g_free (f->tags);
		f->tags = before;
		check_sheet (f);

		fixture_free (f);
	}
}

static void
test_resize_noop_and_extent (void)
{
	Fixture *f = fixture_new ();
	GnmStyle *style = gnm_style_new ();
	GnmRange r, ext;
	gboolean err = TRUE;

	gnm_style_set_pattern (style, 1);
	range_init (&r, 3, 4, COLS - 1, 6);
	sheet_style_apply_range (f->sheet, &r, style);

	g_assert_null (gnm_sheet_resize (f->sheet, COLS, ROWS, NULL, &err));
	g_assert_false (err);

	range_init (&ext, 3, 4, 3, 4);
	sheet_style_get_extent (f->sheet, &ext);
	g_assert_true (range_equal (&ext, &r));

	g_object_unref (gnm_sheet_resize (f->sheet, 2 * COLS, 2 * ROWS,
					  NULL, &err));
	range_init (&ext, 3, 4, 3, 4);
	sheet_style_get_extent (f->sheet, &ext);
	r.end.col = 2 * COLS - 1;
	g_assert_true (range_equal (&ext, &r));

	fixture_free (f);
}

static void
test_resize_expressions (void)
{
	Fixture *f = fixture_new ();

	add_expr_styles (f, 1, 1);
	resize (f, 2 * COLS, 2 * ROWS, NULL);
	check_expr_styles (f, 1, 1, "$J$10>0");

	// Dependencies must still be tracked after the rebuild.
	insdel (f, FALSE, TRUE, 5, 3, NULL);
	check_expr_styles (f, 1, 1, "$J$13>0");

	resize (f, COLS, ROWS, NULL);
	insdel (f, TRUE, TRUE, 5, 2, NULL);
	check_expr_styles (f, 1, 1, "$L$13>0");

	fixture_free (f);
}

static void
test_resize_auto_pattern_color (void)
{
	Fixture *f = fixture_new ();
	GnmStyle *style = gnm_style_new ();
	GnmColor *color;
	GnmRange r;
	guint32 expected;

	sheet_style_set_auto_pattern_color (f->sheet,
					    gnm_color_new_rgb8 (0xff, 0, 0));
	color = sheet_style_get_auto_pattern_color (f->sheet);
	expected = color->go_color;
	gnm_color_unref (color);

	// A style linked after the colour was set.
	gnm_style_set_pattern_color (style, gnm_color_new_auto_pattern ());
	range_init (&r, 3, 3, 5, 5);
	sheet_style_apply_range (f->sheet, &r, style);

	resize (f, 2 * COLS, 2 * ROWS, NULL);

	color = sheet_style_get_auto_pattern_color (f->sheet);
	g_assert_cmphex (color->go_color, ==, expected);
	gnm_color_unref (color);

	// The surviving style uses it too.
	color = gnm_style_get_pattern_color (sheet_style_get (f->sheet, 4, 4));
	g_assert_cmphex (color->go_color, ==, expected);

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Several operations, then undo them all in reverse order.

typedef struct {
	GOUndo *undo;
	int cols, rows;		// State before the operation
	guint8 *tags;
} UndoStep;

static void
test_undo_stack (void)
{
	int run;

	for (run = 0; run < 20; run++) {
		Fixture *f = fixture_new ();
		UndoStep steps[12];
		int n_steps = 0;

		paint_pattern (f);

		while (n_steps < (int)G_N_ELEMENTS (steps)) {
			UndoStep *step = steps + n_steps;
			int op = g_test_rand_int_range (0, 9);

			step->undo = NULL;
			step->cols = f->cols;
			step->rows = f->rows;
			step->tags = g_memdup2 (f->tags,
						(size_t)f->cols * f->rows);

			if (op < 8) {
				gboolean is_cols = op & 1;
				gboolean is_insert = op < 4;
				int n = is_cols ? f->cols : f->rows;
				// Stay near the pattern so that the
				// operations interact.
				int pos = g_test_rand_int_range (0, 64);
				int count = g_test_rand_int_range
					(1, MIN (n - pos, 40) + 1);
				insdel (f, is_cols, is_insert, pos, count,
					&step->undo);
			} else {
				resize (f,
					COLS << g_test_rand_int_range (0, 2),
					ROWS << g_test_rand_int_range (0, 2),
					&step->undo);
			}
			check_sheet (f);

			// A resize to the current size has nothing to undo.
			if (step->undo)
				n_steps++;
			else
				g_free (step->tags);
		}

		while (n_steps > 0) {
			UndoStep *step = steps + --n_steps;

			go_undo_undo (step->undo);
			g_object_unref (step->undo);
			f->cols = step->cols;
			f->rows = step->rows;
			g_free (f->tags);
			f->tags = step->tags;
			check_sheet (f);
		}

		fixture_free (f);
	}
}

// Expressions held by styles must also survive a stack of undos.
static void
test_undo_stack_expressions (void)
{
	// is_cols, is_insert, pos, count
	static int const ops[][4] = {
		{ FALSE, TRUE, 5, 3 },		// Above the referenced cell
		{ TRUE, TRUE, 0, 2 },		// Moves the styled cell too
		{ FALSE, FALSE, 12, 1 },	// Deletes the referenced row
		{ TRUE, TRUE, 5, 4 },
		{ FALSE, TRUE, 0, 4 }
	};
	// Position of the styled cell and its reference after i operations.
	static struct { int col, row; char const *expr; } const states[] = {
		{ 1, 1, "$J$10>0" },
		{ 1, 1, "$J$13>0" },
		{ 3, 1, "$L$13>0" },
		{ 3, 1, "#REF!>0" },
		{ 3, 1, "#REF!>0" },
		{ 3, 5, "#REF!>0" }
	};
	Fixture *f = fixture_new ();
	GOUndo *undos[G_N_ELEMENTS (ops)];
	int i;

	G_STATIC_ASSERT (G_N_ELEMENTS (states) == G_N_ELEMENTS (ops) + 1);

	add_expr_styles (f, 1, 1);
	for (i = 0; i < (int)G_N_ELEMENTS (ops); i++) {
		insdel (f, ops[i][0], ops[i][1], ops[i][2], ops[i][3],
			&undos[i]);
		check_expr_styles (f, states[i + 1].col, states[i + 1].row,
				   states[i + 1].expr);
	}

	while (i-- > 0) {
		go_undo_undo (undos[i]);
		g_object_unref (undos[i]);
		check_expr_styles (f, states[i].col, states[i].row,
				   states[i].expr);
	}

	fixture_free (f);
}

// -------------------------------------------------------------------------
// Duplicating a sheet

// A fixture for a copy of @f's sheet, with a copy of its model.
static Fixture *
fixture_dup (Fixture *f)
{
	Fixture *d = g_new0 (Fixture, 1);

	*d = *f;
	d->sheet = sheet_dup (f->sheet);
	workbook_sheet_attach (f->wb, d->sheet);
	d->tags = g_memdup2 (f->tags, (size_t)f->cols * f->rows);

	return d;
}

// Free a fixture from fixture_dup; the workbook belongs to the original.
static void
fixture_dup_free (Fixture *d)
{
	g_free (d->tags);
	g_free (d);
}

static void
test_dup (gconstpointer data)
{
	int what = GPOINTER_TO_INT (data);
	Fixture *f = fixture_new_sized ((what & 1) ? 2 * COLS : COLS,
					(what & 2) ? 2 * ROWS : ROWS);
	Fixture *d;

	paint_pattern (f);
	d = fixture_dup (f);
	check_sheet (d);
	check_sheet (f);

	// Each sheet can change without affecting the other.
	insdel (d, TRUE, TRUE, 12, 5, NULL);
	insdel (d, FALSE, FALSE, 0, 20, NULL);
	paint (d, 30, 30, 40, 40, 1);
	check_sheet (d);
	check_sheet (f);

	insdel (f, FALSE, TRUE, 15, 7, NULL);
	insdel (f, TRUE, FALSE, 10, 4, NULL);
	paint (f, 60, 60, 70, 70, 2);
	check_sheet (f);
	check_sheet (d);

	// The copy must not depend on the original staying around.
	workbook_sheet_delete (f->sheet);
	check_sheet (d);
	insdel (d, TRUE, TRUE, 3, 2, NULL);
	check_sheet (d);

	fixture_dup_free (d);
	fixture_free (f);
}

static void
test_dup_auto_pattern_color (void)
{
	Fixture *f = fixture_new ();
	Fixture *d;
	GnmStyle *style = gnm_style_new ();
	GnmColor *color;
	GnmRange r;
	guint32 expected;

	sheet_style_set_auto_pattern_color (f->sheet,
					    gnm_color_new_rgb8 (0xff, 0, 0));
	color = sheet_style_get_auto_pattern_color (f->sheet);
	expected = color->go_color;
	gnm_color_unref (color);

	gnm_style_set_pattern_color (style, gnm_color_new_auto_pattern ());
	range_init (&r, 3, 3, 5, 5);
	sheet_style_apply_range (f->sheet, &r, style);

	d = fixture_dup (f);
	color = sheet_style_get_auto_pattern_color (d->sheet);
	g_assert_cmphex (color->go_color, ==, expected);
	gnm_color_unref (color);
	color = gnm_style_get_pattern_color (sheet_style_get (d->sheet, 4, 4));
	g_assert_cmphex (color->go_color, ==, expected);

	fixture_dup_free (d);
	fixture_free (f);
}

// Conditions and validations of the copy must belong to the copy.
static void
check_expr_owner (Sheet *sheet, int col, int row)
{
	GnmStyle const *style = sheet_style_get (sheet, col, row);
	GnmValidation const *v = gnm_style_get_validation (style);
	GPtrArray const *details = gnm_style_conditions_details
		(gnm_style_get_conditions (style));
	GnmStyleCond const *cond = g_ptr_array_index (details, 0);

	g_assert_true (v->deps[0].base.sheet == sheet);
	g_assert_true (cond->deps[0].base.sheet == sheet);
}

static void
test_dup_expressions (void)
{
	Fixture *f = fixture_new ();
	Fixture *d;

	add_expr_styles (f, 1, 1);
	d = fixture_dup (f);

	check_expr_styles (d, 1, 1, "$J$10>0");
	check_expr_owner (d->sheet, 1, 1);
	check_expr_owner (f->sheet, 1, 1);

	// Each follows changes to its own sheet only.
	insdel (d, FALSE, TRUE, 5, 3, NULL);
	check_expr_styles (d, 1, 1, "$J$13>0");
	check_expr_styles (f, 1, 1, "$J$10>0");
	insdel (f, TRUE, TRUE, 5, 2, NULL);
	check_expr_styles (f, 1, 1, "$L$10>0");
	check_expr_styles (d, 1, 1, "$J$13>0");

	workbook_sheet_delete (f->sheet);
	insdel (d, TRUE, TRUE, 0, 1, NULL);
	check_expr_styles (d, 2, 1, "$K$13>0");

	fixture_dup_free (d);
	fixture_free (f);
}

static void
test_dup_hyperlink (void)
{
	Fixture *f = fixture_new ();
	Fixture *d;
	GnmStyle *style = gnm_style_new ();
	GnmHLink *link;
	GnmRange r;

	link = gnm_hlink_new (gnm_hlink_url_get_type (), f->sheet);
	gnm_hlink_set_target (link, "http://www.gnumeric.org/");
	gnm_style_set_hlink (style, link);
	range_init (&r, 2, 2, 4, 4);
	sheet_style_apply_range (f->sheet, &r, style);

	d = fixture_dup (f);
	workbook_sheet_delete (f->sheet);

	link = gnm_style_get_hlink (sheet_style_get (d->sheet, 3, 3));
	g_assert_nonnull (link);
	g_assert_cmpstr (gnm_hlink_get_target (link), ==,
			 "http://www.gnumeric.org/");
	g_assert_true (gnm_hlink_get_sheet (link) == d->sheet);

	fixture_dup_free (d);
	fixture_free (f);
}

// -------------------------------------------------------------------------

// The preview widgets of dialogs use a sheet that belongs to no workbook.
// Destroying one must not cause criticals, which are fatal here.
static void
test_detached_sheet (void)
{
	Fixture *f = fixture_new ();
	Sheet *sheet;

	// The handling of conditional formats, which is what went wrong,
	// only gets involved once some sheet has had one.
	add_expr_styles (f, 1, 1);

	sheet = g_object_new (GNM_SHEET_TYPE,
			      "rows", ROWS,
			      "columns", COLS,
			      NULL);
	g_object_unref (sheet);

	// Other sheets are unaffected.
	check_expr_styles (f, 1, 1, "$J$10>0");

	fixture_free (f);
}

// A sheet without a workbook can hold styles with expressions, too.
static void
test_detached_sheet_expressions (void)
{
	Fixture *f = fixture_new ();
	Fixture d = { 0 };
	GnmStyle const *style;

	add_expr_styles (f, 1, 1);
	style = sheet_style_get (f->sheet, 1, 1);

	d.sheet = g_object_new (GNM_SHEET_TYPE,
				"rows", ROWS,
				"columns", COLS,
				NULL);
	gnm_style_ref (style);
	sheet_style_apply_pos (d.sheet, 2, 3, (GnmStyle *)style);
	check_expr_styles (&d, 2, 3, "$J$10>0");
	check_expr_owner (d.sheet, 2, 3);

	// Several separate areas, then punch a hole and remove all.
	{
		GnmRange r;

		range_init (&r, 5, 5, 20, 20);
		gnm_style_ref (style);
		sheet_style_apply_range (d.sheet, &r, (GnmStyle *)style);
		range_init (&r, 8, 8, 10, 10);
		sheet_style_apply_range (d.sheet, &r,
					 sheet_style_default (d.sheet));
		range_init_full_sheet (&r, d.sheet);
		sheet_style_apply_range (d.sheet, &r,
					 sheet_style_default (d.sheet));
	}

	// A condition that reads another sheet, which then changes.
	{
		GnmStyle *s2 = gnm_style_new ();
		GnmStyleConditions *sc = gnm_style_conditions_new (f->sheet);
		GnmStyleCond *cond = gnm_style_cond_new
			(GNM_STYLE_COND_CUSTOM, f->sheet);
		GnmExprTop const *texpr = parse (f->sheet, "Sheet1!$J$10>0");

		GnmStyle *overlay = gnm_style_new ();

		gnm_style_set_font_italic (overlay, TRUE);
		gnm_style_cond_set_overlay (cond, overlay);
		gnm_style_unref (overlay);
		gnm_style_cond_set_expr (cond, texpr, 0);
		gnm_expr_top_unref (texpr);
		gnm_style_conditions_insert (sc, cond, -1);
		gnm_style_cond_free (cond);
		gnm_style_set_conditions (s2, sc);
		sheet_style_apply_pos (d.sheet, 7, 7, s2);
		insdel (f, FALSE, TRUE, 40, 2, NULL);
	}

	// A hyperlink
	{
		GnmStyle *s3 = gnm_style_new ();
		GnmHLink *link = gnm_hlink_new (gnm_hlink_url_get_type (),
						f->sheet);
		gnm_hlink_set_target (link, "http://www.gnumeric.org/");
		gnm_style_set_hlink (s3, link);
		sheet_style_apply_pos (d.sheet, 9, 9, s3);
	}

	// Leave styles with expressions for destruction to deal with.
	gnm_style_ref (style);
	sheet_style_apply_pos (d.sheet, 2, 3, (GnmStyle *)style);
	g_object_unref (d.sheet);

	// The other sheet still works.
	insdel (f, FALSE, TRUE, 40, 2, NULL);

	// The original is unaffected.
	check_expr_styles (f, 1, 1, "$J$10>0");
	check_expr_owner (f->sheet, 1, 1);

	fixture_free (f);
}

// -------------------------------------------------------------------------

// Random operations checked against the model.
static void
test_random (void)
{
	int run, step;

	for (run = 0; run < 10; run++) {
		Fixture *f = fixture_new ();

		for (step = 0; step < 40; step++) {
			gboolean is_cols = g_test_rand_bit ();
			int n = is_cols ? f->cols : f->rows;
			int op = g_test_rand_int_range (0, 10);

			if (op < 4) {
				int c0 = g_test_rand_int_range (0, f->cols);
				int r0 = g_test_rand_int_range (0, f->rows);
				// Often run to the edge of the sheet.
				int c1 = g_test_rand_bit ()
					? f->cols - 1
					: g_test_rand_int_range (c0, f->cols);
				int r1 = g_test_rand_bit ()
					? f->rows - 1
					: g_test_rand_int_range (r0, f->rows);
				paint (f, c0, r0, c1, r1,
				       g_test_rand_int_range (0, N_TAGS));
			} else if (op < 9) {
				gboolean is_insert = op < 7;
				int pos = g_test_rand_int_range (0, n);
				int count = g_test_rand_int_range
					(1, MIN (n - pos, 20) + 1);
				insdel (f, is_cols, is_insert, pos, count, NULL);
			} else {
				resize (f,
					COLS << g_test_rand_int_range (0, 2),
					ROWS << g_test_rand_int_range (0, 2),
					NULL);
			}

			if (g_test_verbose ())
				g_test_message ("run %d step %d op %d",
						run, step, op);
			check_sheet (f);
		}

		fixture_free (f);
	}
}

// -------------------------------------------------------------------------

static void
register_sheet_style_tests (void)
{
	static const char * const axis[2] = { "rows", "cols" };
	static const char * const dims[4] = { NULL, "cols", "rows", "both" };
	int i;

	g_test_add_func ("/sheet-style/apply", test_apply);

	for (i = 0; i < 2; i++) {
#define ADD(name_,func_) do {						\
		char *path = g_strdup_printf ("/sheet-style/%s/%s",	\
					      name_, axis[i]);		\
		g_test_add_data_func (path, GINT_TO_POINTER (i), func_); \
		g_free (path);						\
	} while (0)
		ADD ("insert", test_insert);
		ADD ("delete", test_delete);
		ADD ("delete-tail", test_delete_tail);
		ADD ("insdel-explicit", test_insdel_explicit);
		ADD ("insdel-undo", test_insdel_undo);
		ADD ("borders", test_borders);
#undef ADD
	}

	g_test_add_func ("/sheet-style/expressions", test_expressions);
	g_test_add_func ("/sheet-style/other-sheet", test_other_sheet);

	for (i = 1; i < 4; i++) {
		char *path = g_strdup_printf ("/sheet-style/resize/grow/%s",
					      dims[i]);
		g_test_add_data_func (path, GINT_TO_POINTER (i),
				      test_resize_grow);
		g_free (path);
		path = g_strdup_printf ("/sheet-style/resize/shrink/%s",
					dims[i]);
		g_test_add_data_func (path, GINT_TO_POINTER (i),
				      test_resize_shrink);
		g_free (path);
	}
	g_test_add_func ("/sheet-style/resize/most-common",
			 test_resize_most_common);
	g_test_add_func ("/sheet-style/resize/large", test_resize_large);
	g_test_add_func ("/sheet-style/resize/undo", test_resize_undo);
	g_test_add_func ("/sheet-style/resize/noop-extent",
			 test_resize_noop_and_extent);
	g_test_add_func ("/sheet-style/resize/expressions",
			 test_resize_expressions);
	g_test_add_func ("/sheet-style/resize/auto-pattern-color",
			 test_resize_auto_pattern_color);

	g_test_add_func ("/sheet-style/undo-stack/random", test_undo_stack);
	g_test_add_func ("/sheet-style/undo-stack/expressions",
			 test_undo_stack_expressions);
	for (i = 0; i < 4; i++) {
		static const char * const size[4] = {
			"default", "wide", "tall", "large"
		};
		char *path = g_strdup_printf ("/sheet-style/dup/%s", size[i]);
		g_test_add_data_func (path, GINT_TO_POINTER (i), test_dup);
		g_free (path);
	}
	g_test_add_func ("/sheet-style/dup/auto-pattern-color",
			 test_dup_auto_pattern_color);
	g_test_add_func ("/sheet-style/dup/expressions", test_dup_expressions);
	g_test_add_func ("/sheet-style/dup/hyperlink", test_dup_hyperlink);
	g_test_add_func ("/sheet-style/detached-sheet", test_detached_sheet);
	g_test_add_func ("/sheet-style/detached-sheet-expressions",
			 test_detached_sheet_expressions);
	g_test_add_func ("/sheet-style/random", test_random);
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

	register_sheet_style_tests ();
	res = g_test_run ();

	g_object_unref (ctxt);
	gnm_shutdown ();
	gnm_pre_parse_shutdown ();

	return res;
}
