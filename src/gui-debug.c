/*
 * gui-debug.c: A small script driver for testing the GUI.
 *
 * Enabled with
 *
 *	GNM_DEBUG=gui-test GNM_GUI_TEST_SCRIPT=script.txt gnumeric ...
 *
 * The script is a plain text file with one command per line.  Blank lines
 * and comments (a '#' that starts the line or is preceded by white space
 * and followed by white space or end of line) are ignored.
 *
 * SYNTAX
 *
 *   COMMAND[option,option] argument argument ...
 *
 * White space separates arguments and is never part of one.  An argument
 * is made of plain text and quoted strings glued together.  A quoted
 * string is 'text' or "text" with go_strunescape rules: a backslash makes
 * the next character literal, and nothing else is special in there.  So
 * "a b", a" "b and 'a b' are all the same argument.  An unterminated string
 * is an error.  The same rules apply to every command, which is why Expect
 * can say Expect A1 "two words".  Only Press gives [ any meaning.
 *
 * TARGETS (what to click)
 *
 *   A1                a cell
 *   row 42            the header of a row
 *   column AZ         the header of a column  ("col" also works)
 *   corner            the select-all button where the headers meet
 *   tab "Sheet2"      the tab of a sheet.  "tab 2" is the second tab,
 *                     unless there is a sheet named 2.
 *   FontBold          an action by its name.  The toolbar button is clicked
 *                     if there is one, else the action is activated.
 *
 * The pixel position of a target is computed from the sheet geometry.  The
 * script never mentions pixels.  A target that is scrolled out of view is
 * scrolled into view first.
 *
 * COMMANDS
 *
 *   Click[options] TARGET   Send mouse events to the target.
 *      left right middle    Which button.  Left is the default.
 *      double triple        Several clicks.  A double click is press,
 *                           release, press, release.
 *      shift ctrl alt       Hold a modifier while clicking.
 *      down                 Only press, and keep holding the button.
 *      up                   Only release the button held by "down".
 *
 *   Move[options] TARGET    Move the pointer there.  The button held with
 *                           Click[down] stays held, so this is how to drag.
 *                           Takes shift, ctrl and alt.
 *
 *   Select A3:A10           Click the first cell, shift-click the last.
 *
 *   Press ARG...            Send key events.  Plain text and quoted strings
 *                           are typed character by character.  [spec] is a
 *                           single key, written the way GTK writes
 *                           accelerators, so the names are GDK's:
 *                           [Return] [Escape] [Page_Up] [space]
 *                           [<Control>c] [<Control><Shift>Tab].
 *                           An unknown key name is an error, so use
 *                           [bracketleft] to type a bracket, or quote it.
 *                           Use "a b" or [space] to type a space.
 *
 *   Expect A2 13            Check the rendered text of a cell.
 *   ExpectEntry A2 =A1+1    Check the entered text of a cell.
 *   ExpectSelection A1:B3   Check the selection, as the name box shows it.
 *   ExpectSheet Sheet2      Check the name of the current sheet.
 *      The text to compare with is the arguments glued together.
 *
 *   Save out.gnumeric [saver-id]
 *                           Save without going through a dialog.  The saver
 *                           comes from the file name unless given.
 *   Sleep 100               Pause (milliseconds).
 *   Echo some text          Print the arguments, separated by spaces.
 *   Quit                    End the script (implicit at the end).
 *
 * Every command is executed from a low priority idle handler, so all
 * pending redraws, recalculations and so on will have been dealt with
 * before the next step.  The first failing command prints a message and
 * makes gnumeric exit with status 1.  It is also an error to end the
 * script with a mouse button still held.  GNM_GUI_TEST_TIMEOUT (seconds,
 * default 60) puts an upper limit on the run, exit status 2.
 */

#include <gnumeric-config.h>
#include <gnumeric.h>
#include <gui-debug.h>

#include <application.h>
#include <cell.h>
#include <gnumeric-conf.h>
#include <gutils.h>
#include <item-bar.h>
#include <parse-util.h>
#include <ranges.h>
#include <selection.h>
#include <sheet.h>
#include <sheet-control-gui.h>
#include <sheet-control-gui-priv.h>
#include <sheet-view.h>
#include <wbc-gtk-impl.h>
#include <wbc-gtk.h>
#include <workbook-priv.h>
#include <workbook-view.h>
#include <workbook.h>
#include <gnm-pane-impl.h>
#include <widgets/gnm-notebook.h>

#include <goffice/goffice.h>
#include <gdk/gdkkeysyms.h>
#include <string.h>
#include <stdlib.h>

typedef struct {
	GPtrArray *lines;	/* of char*, 0-based */
	guint     next;		/* index of the next line to run */
	guint     cur;		/* index of the line being run */
	gboolean  started;

	/* The mouse button held by Click[down], if any */
	struct {
		gboolean active;
		guint button;
		guint state;	/* the modifiers it was pressed with */
	} held;
} GuiTest;

static GuiTest gt;

/* ------------------------------------------------------------------------- */

static void gt_schedule (guint delay_ms);

static void
gt_fail (const char *fmt, ...) G_GNUC_PRINTF (1, 2) G_GNUC_NORETURN;

static void
gt_fail (const char *fmt, ...)
{
	va_list args;
	char *msg;

	va_start (args, fmt);
	msg = g_strdup_vprintf (fmt, args);
	va_end (args);

	g_printerr ("gui-test: line %u: FAIL: %s\n", gt.cur + 1, msg);
	g_free (msg);
	fflush (stderr);
	exit (1);
}

static gboolean
cb_timeout (G_GNUC_UNUSED gpointer data)
{
	g_printerr ("gui-test: timeout after line %u\n", gt.cur + 1);
	fflush (stderr);
	exit (2);
	return FALSE;
}

/* ------------------------------------------------------------------------- */

static WBCGtk *
gt_wbcg (void)
{
	GList *l;

	for (l = gnm_app_workbook_list (); l; l = l->next) {
		Workbook *wb = l->data;
		WBCGtk *res = NULL;

		WORKBOOK_FOREACH_CONTROL (wb, wbv, wbc, {
			if (!res && GNM_IS_WBC_GTK (wbc))
				res = WBC_GTK (wbc);
		});
		if (res)
			return res;
	}
	return NULL;
}

static GdkDevice *
gt_keyboard (GdkWindow *w)
{
	return gdk_seat_get_keyboard (gdk_display_get_default_seat
				      (gdk_window_get_display (w)));
}

static GdkDevice *
gt_pointer (GdkWindow *w)
{
	return gdk_seat_get_pointer (gdk_display_get_default_seat
				     (gdk_window_get_display (w)));
}

static guint32
gt_time (void)
{
	return (guint32)(g_get_monotonic_time () / 1000);
}

static gboolean
gt_is_comment (const char *p)
{
	return p[0] == '#' && (p[1] == 0 || g_ascii_isspace (p[1]));
}

/* ------------------------------------------------------------------------- */
/* Keyboard */

static void
gt_send_key_event (GtkWidget *toplevel, guint keyval, guint state,
		   gboolean press)
{
	GdkWindow *win = gtk_widget_get_window (toplevel);
	GdkKeymap *keymap = gdk_keymap_get_for_display (gdk_window_get_display (win));
	GdkEvent *ev = gdk_event_new (press ? GDK_KEY_PRESS : GDK_KEY_RELEASE);
	GdkKeymapKey *keys = NULL;
	gint n_keys = 0;
	guint32 uc;

	ev->key.window = g_object_ref (win);
	ev->key.send_event = TRUE;
	ev->key.time = gt_time ();
	ev->key.keyval = keyval;
	ev->key.state = state;

	if (gdk_keymap_get_entries_for_keyval (keymap, keyval, &keys, &n_keys) &&
	    n_keys > 0) {
		ev->key.hardware_keycode = keys[0].keycode;
		ev->key.group = keys[0].group;
		if (keys[0].level & 1)
			ev->key.state |= GDK_SHIFT_MASK;
	}
	g_free (keys);

	uc = gdk_keyval_to_unicode (keyval);
	if (uc && !(state & GDK_CONTROL_MASK) && g_unichar_isprint (uc)) {
		char buf[8];
		int len = g_unichar_to_utf8 (uc, buf);
		buf[len] = 0;
		ev->key.string = g_strdup (buf);
		ev->key.length = len;
	} else {
		ev->key.string = g_strdup ("");
		ev->key.length = 0;
	}

	if (!press)
		ev->key.state |= GDK_RELEASE_MASK;
	gdk_event_set_device (ev, gt_keyboard (win));
	gtk_main_do_event (ev);
	gdk_event_free (ev);
}

static void
gt_key (WBCGtk *wbcg, guint keyval, guint state)
{
	GtkWidget *top = GTK_WIDGET (wbcg_toplevel (wbcg));
	gt_send_key_event (top, keyval, state, TRUE);
	gt_send_key_event (top, keyval, state, FALSE);
}

/*
 * Key specs use GTK's accelerator syntax, so key names are GDK's:
 * "Return", "Escape", "Page_Up", "<Control>c", "<Control><Shift>Tab".
 */
static gboolean
gt_parse_keyspec (const char *spec, guint *keyval, guint *mods)
{
	GdkModifierType m = 0;
	guint kv = 0;

	gtk_accelerator_parse (spec, &kv, &m);
	if (kv == 0)
		return FALSE;

	/* A real shifted letter arrives as the upper case keyval. */
	if ((m & GDK_SHIFT_MASK) && gdk_keyval_is_lower (kv))
		kv = gdk_keyval_to_upper (kv);

	*keyval = kv;
	*mods = m;
	return TRUE;
}

/*
 * P points at "[spec]".  Returns the position after it.  A bracket that
 * does not start a valid key spec is an error rather than literal text, so
 * that typos in key names do not go unnoticed.
 */
static const char *
gt_keyspec (const char *p, guint *keyval, guint *mods)
{
	const char *e = strchr (p + 1, ']');
	char *spec;

	if (!e)
		gt_fail ("Unterminated [ in key specification");
	spec = g_strndup (p + 1, e - (p + 1));
	if (!gt_parse_keyspec (spec, keyval, mods))
		gt_fail ("Unknown key [%s]", spec);
	g_free (spec);
	return e + 1;
}

/* ------------------------------------------------------------------------- */
/* Arguments */

typedef struct {
	char *text;		/* NULL for a key */
	guint keyval, mods;
} GtTok;

static void
gt_tok_free (gpointer data)
{
	GtTok *t = data;
	g_free (t->text);
	g_free (t);
}

static void
gt_flush (GPtrArray *toks, GString **cur)
{
	GtTok *t;
	if (!*cur)
		return;
	t = g_new0 (GtTok, 1);
	t->text = g_string_free (*cur, FALSE);
	*cur = NULL;
	g_ptr_array_add (toks, t);
}

/*
 * Split S into arguments, see the documentation at the top.  If KEYS then
 * [spec] is an argument of its own with a keyval, otherwise [ is plain text.
 */
static GPtrArray *
gt_tokenize (const char *s, gboolean keys)
{
	GPtrArray *toks = g_ptr_array_new_with_free_func (gt_tok_free);
	GString *cur = NULL;
	const char *p = s;
	gboolean boundary = TRUE;

	while (*p) {
		if (g_ascii_isspace (*p)) {
			gt_flush (toks, &cur);
			while (g_ascii_isspace (*p))
				p++;
			boundary = TRUE;
			continue;
		}

		if (boundary && gt_is_comment (p))
			break;
		boundary = FALSE;

		if (keys && *p == '[') {
			GtTok *t = g_new0 (GtTok, 1);
			gt_flush (toks, &cur);
			p = gt_keyspec (p, &t->keyval, &t->mods);
			g_ptr_array_add (toks, t);
			boundary = TRUE;
			continue;
		}

		if (!cur)
			cur = g_string_new (NULL);

		if (*p == '\'' || *p == '"') {
			p = go_strunescape (cur, p);
			if (!p)
				gt_fail ("Unterminated quoted string");
		} else {
			const char *next = g_utf8_next_char (p);
			g_string_append_len (cur, p, next - p);
			p = next;
		}
	}
	gt_flush (toks, &cur);
	return toks;
}

/* The text arguments as a NULL terminated vector, owned by TOKS. */
static const char **
gt_words (GPtrArray *toks)
{
	const char **w = g_new0 (const char *, toks->len + 1);
	guint i;

	for (i = 0; i < toks->len; i++) {
		GtTok *t = g_ptr_array_index (toks, i);
		if (!t->text)
			gt_fail ("A [key] only makes sense for Press");
		w[i] = t->text;
	}
	return w;
}

static guint
gt_nwords (const char **w)
{
	guint n = 0;
	while (w[n])
		n++;
	return n;
}

/* All the arguments from FROM on, glued together. */
static char *
gt_join (const char **w, guint from, const char *sep)
{
	GString *s = g_string_new (NULL);
	guint i;

	for (i = from; w[i]; i++) {
		if (i > from)
			g_string_append (s, sep);
		g_string_append (s, w[i]);
	}
	return g_string_free (s, FALSE);
}

/* ------------------------------------------------------------------------- */
/* Targets */

typedef enum { GT_CELL, GT_HEADER, GT_CORNER, GT_TAB, GT_ACTION } GtKind;

typedef struct {
	GtKind kind;
	GtkWidget *widget;	/* the widget that gets the event */
	GdkWindow *window;	/* the window the event claims to be in */
	gboolean via_main;	/* gtk_main_do_event, or gtk_widget_event */
	double x, y;		/* in window coordinates */
	char *action;
} GtTarget;

static void
gt_target_clear (GtTarget *t)
{
	g_free (t->action);
	memset (t, 0, sizeof *t);
}

static gboolean
gt_parse_cell (const char *s, Sheet *sheet, GnmCellPos *pos)
{
	const char *rest;

	if (!sheet)
		return FALSE;
	rest = cellpos_parse (s, gnm_sheet_get_size (sheet), pos, TRUE);
	return rest && *rest == 0;
}

/*
 * Pixel position, along one axis in canvas coordinates, of the middle of
 * column or row IDX in PANE.  FALSE if it is not shown in that pane.
 */
static gboolean
gt_axis_middle (SheetControlGUI *scg, GnmPane *pane, gboolean is_col, int idx,
		double *res)
{
	Sheet *sheet = scg_sheet (scg);
	ColRowInfo const *ci;
	int first = is_col ? pane->first.col : pane->first.row;
	int last = is_col ? pane->last_visible.col : pane->last_visible.row;

	if (idx < first || idx > last)
		return FALSE;
	ci = is_col ? sheet_col_get_info (sheet, idx)
		: sheet_row_get_info (sheet, idx);
	if (!ci->visible)
		return FALSE;

	*res = (is_col ? pane->first_offset.x : pane->first_offset.y) +
		scg_colrow_distance_get (scg, is_col, first, idx) +
		ci->size_pixels / 2.0;
	return TRUE;
}

/* Canvas to window coordinates */
static void
gt_canvas_to_window (GocCanvas *c, double *x, double *y)
{
	*x -= c->scroll_x1 * c->pixels_per_unit;
	*y -= c->scroll_y1 * c->pixels_per_unit;
}

static void
gt_set_canvas_target (GtTarget *t, GocCanvas *c, double x, double y)
{
	gt_canvas_to_window (c, &x, &y);
	t->widget = GTK_WIDGET (c);
	t->window = gtk_layout_get_bin_window (GTK_LAYOUT (c));
	t->via_main = TRUE;
	t->x = x;
	t->y = y;
}

static void
gt_flush_events (void)
{
	while (gtk_events_pending ())
		gtk_main_iteration ();
}

/*
 * Find a pane showing the cell, or the row or column header if COL or ROW is
 * negative.  Returns FALSE if the thing is not on screen.
 */
static gboolean
gt_find_in_panes (SheetControlGUI *scg, int col, int row, GtTarget *t)
{
	int i;

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		double x, y;

		if (!pane)
			continue;

		if (col >= 0 && row >= 0) {
			if (!gt_axis_middle (scg, pane, TRUE, col, &x) ||
			    !gt_axis_middle (scg, pane, FALSE, row, &y))
				continue;
			t->kind = GT_CELL;
			gt_set_canvas_target (t, GOC_CANVAS (pane), x, y);
			return TRUE;
		} else if (col >= 0) {
			GocCanvas *c = pane->col.canvas;
			int ind, h;
			if (!c || !gt_axis_middle (scg, pane, TRUE, col, &x))
				continue;
			ind = gnm_item_bar_indent (pane->col.item);
			h = gtk_widget_get_allocated_height (GTK_WIDGET (c));
			y = ind + (h - ind) / 2.0;
			t->kind = GT_HEADER;
			gt_set_canvas_target (t, c, x, y);
			return TRUE;
		} else {
			GocCanvas *c = pane->row.canvas;
			int ind, w;
			if (!c || !gt_axis_middle (scg, pane, FALSE, row, &y))
				continue;
			ind = gnm_item_bar_indent (pane->row.item);
			w = gtk_widget_get_allocated_width (GTK_WIDGET (c));
			x = ind + (w - ind) / 2.0;
			t->kind = GT_HEADER;
			gt_set_canvas_target (t, c, x, y);
			return TRUE;
		}
	}
	return FALSE;
}

/* COL and ROW as above.  Scrolls into view if need be. */
static void
gt_cell_like_target (WBCGtk *wbcg, int col, int row, const char *what,
		     GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);

	if (!scg)
		gt_fail ("No sheet");

	if (gt_find_in_panes (scg, col, row, t))
		return;

	/* Scroll it into view and let the panes catch up. */
	gnm_sheet_view_make_cell_visible (scg_view (scg),
					  MAX (col, 0), MAX (row, 0), TRUE);
	gt_flush_events ();
	if (!gt_find_in_panes (scg, col, row, t))
		gt_fail ("%s is not visible", what);
}

static void
gt_tab_target (WBCGtk *wbcg, const char *name, GtTarget *t)
{
	SheetControlGUI *scg = NULL;
	GtkWidget *nb = GTK_WIDGET (wbcg->bnotebook);
	GtkWidget *label;
	GtkAllocation a;
	int i;

	for (i = 0; (scg = wbcg_get_nth_scg (wbcg, i)) != NULL; i++)
		if (strcmp (scg_sheet (scg)->name_unquoted, name) == 0)
			break;
	if (!scg) {
		char *end;
		long n = strtol (name, &end, 10);
		if (*name && !*end && n >= 1)
			scg = wbcg_get_nth_scg (wbcg, (int)n - 1);
	}
	if (!scg)
		gt_fail ("No tab %s", name);

	label = scg->label;
	if (!gtk_widget_get_child_visible (label) ||
	    !gtk_widget_get_mapped (label))
		gt_fail ("Tab %s is not visible", name);

	/*
	 * The notebook sorts out which tab was hit by comparing the event
	 * position with the allocations of the labels.
	 */
	gtk_widget_get_allocation (label, &a);
	t->kind = GT_TAB;
	t->widget = nb;
	t->window = gtk_widget_get_window (nb);
	t->via_main = FALSE;
	t->x = a.x + a.width / 2.0;
	t->y = a.y + a.height / 2.0;
}

static void
gt_corner_target (WBCGtk *wbcg, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	GtkWidget *w;
	GtkAllocation a;

	if (!scg || !scg->select_all_btn)
		gt_fail ("No select-all button");
	w = scg->select_all_btn;
	if (!gtk_widget_get_mapped (w))
		gt_fail ("The select-all button is not visible");

	gtk_widget_get_allocation (w, &a);
	t->kind = GT_CORNER;
	t->widget = w;
	t->window = gtk_widget_get_window (w);
	t->via_main = FALSE;
	if (gtk_widget_get_has_window (w)) {
		t->x = a.width / 2.0;
		t->y = a.height / 2.0;
	} else {
		t->x = a.x + a.width / 2.0;
		t->y = a.y + a.height / 2.0;
	}
}

/* Turn the arguments W (from index 0) into a target. */
static void
gt_resolve (WBCGtk *wbcg, const char **w, GtTarget *t)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	GnmCellPos pos;
	guint n = gt_nwords (w);

	memset (t, 0, sizeof *t);
	if (n == 0)
		gt_fail ("Missing target");

	if (n == 1 && gt_parse_cell (w[0], sheet, &pos)) {
		gt_cell_like_target (wbcg, pos.col, pos.row,
				     cellpos_as_string (&pos), t);
	} else if (n == 2 && (g_ascii_strcasecmp (w[0], "column") == 0 ||
			      g_ascii_strcasecmp (w[0], "col") == 0)) {
		char *cell = g_strconcat (w[1], "1", NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			gt_fail ("Bad column %s", w[1]);
		gt_cell_like_target (wbcg, pos.col, -1, "The column header", t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "row") == 0) {
		char *cell = g_strconcat ("A", w[1], NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			gt_fail ("Bad row %s", w[1]);
		gt_cell_like_target (wbcg, -1, pos.row, "The row header", t);
	} else if (n == 1 && g_ascii_strcasecmp (w[0], "corner") == 0) {
		gt_corner_target (wbcg, t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "tab") == 0) {
		gt_tab_target (wbcg, w[1], t);
	} else if (n == 1) {
		t->kind = GT_ACTION;
		t->action = g_strdup (w[0]);
	} else {
		char *s = gt_join (w, 0, " ");
		gt_fail ("Cannot make sense of target \"%s\"", s);
	}
}

/* ------------------------------------------------------------------------- */
/* Mouse */

static guint
gt_button_mask (guint button)
{
	switch (button) {
	case 1: return GDK_BUTTON1_MASK;
	case 2: return GDK_BUTTON2_MASK;
	default: return GDK_BUTTON3_MASK;
	}
}

static void
gt_send_pointer (const GtTarget *t, GdkEventType type, guint button,
		 guint state)
{
	GdkWindow *win = t->window;
	GdkDevice *dev = gt_pointer (win);
	GdkEvent *ev = gdk_event_new (type);
	gint ox = 0, oy = 0;

	gdk_window_get_origin (win, &ox, &oy);
	if (type == GDK_MOTION_NOTIFY) {
		ev->motion.window = g_object_ref (win);
		ev->motion.send_event = TRUE;
		ev->motion.time = gt_time ();
		ev->motion.x = t->x;
		ev->motion.y = t->y;
		ev->motion.x_root = t->x + ox;
		ev->motion.y_root = t->y + oy;
		ev->motion.state = state;
		ev->motion.is_hint = FALSE;
	} else {
		ev->button.window = g_object_ref (win);
		ev->button.send_event = TRUE;
		ev->button.time = gt_time ();
		ev->button.x = t->x;
		ev->button.y = t->y;
		ev->button.x_root = t->x + ox;
		ev->button.y_root = t->y + oy;
		ev->button.button = button;
		ev->button.state = state;
	}
	gdk_event_set_device (ev, dev);
	gdk_event_set_source_device (ev, dev);

	if (t->via_main)
		gtk_main_do_event (ev);
	else
		gtk_widget_event (t->widget, ev);
	gdk_event_free (ev);
}

typedef struct {
	guint button;		/* 1, 2 or 3 */
	int clicks;		/* 1, 2 or 3 */
	guint state;		/* modifiers */
	gboolean down, up;
} GtClickOpts;

static void
gt_parse_options (char **opts, GtClickOpts *o, gboolean allow_buttons)
{
	char **p;

	o->button = 1;
	o->clicks = 1;
	o->state = 0;
	o->down = o->up = FALSE;

	for (p = opts; p && *p; p++) {
		const char *s = *p;
		if (g_ascii_strcasecmp (s, "shift") == 0)
			o->state |= GDK_SHIFT_MASK;
		else if (g_ascii_strcasecmp (s, "ctrl") == 0 ||
			 g_ascii_strcasecmp (s, "control") == 0)
			o->state |= GDK_CONTROL_MASK;
		else if (g_ascii_strcasecmp (s, "alt") == 0)
			o->state |= GDK_MOD1_MASK;
		else if (!allow_buttons)
			gt_fail ("Unknown option [%s]", s);
		else if (g_ascii_strcasecmp (s, "left") == 0)
			o->button = 1;
		else if (g_ascii_strcasecmp (s, "middle") == 0)
			o->button = 2;
		else if (g_ascii_strcasecmp (s, "right") == 0)
			o->button = 3;
		else if (g_ascii_strcasecmp (s, "double") == 0)
			o->clicks = 2;
		else if (g_ascii_strcasecmp (s, "triple") == 0)
			o->clicks = 3;
		else if (g_ascii_strcasecmp (s, "down") == 0)
			o->down = TRUE;
		else if (g_ascii_strcasecmp (s, "up") == 0)
			o->up = TRUE;
		else
			gt_fail ("Unknown option [%s]", s);
	}

	if (o->down && o->up)
		gt_fail ("[down] and [up] do not go together");
	if ((o->down || o->up) && o->clicks != 1)
		gt_fail ("[double] and [triple] need a complete click");
}

static void
gt_click_action (WBCGtk *wbcg, const char *name)
{
	GtkAction *a = wbcg_find_action (wbcg, name);
	GSList *proxies, *l;
	GtkWidget *button = NULL;

	if (!a)
		gt_fail ("No such action: %s", name);
	if (!gtk_action_is_sensitive (a))
		gt_fail ("Action %s is not sensitive", name);

	proxies = gtk_action_get_proxies (a);
	for (l = proxies; l; l = l->next) {
		GtkWidget *w = l->data;
		if (GTK_IS_TOOL_ITEM (w) && gtk_widget_get_mapped (w)) {
			GtkWidget *child = gtk_bin_get_child (GTK_BIN (w));
			if (GTK_IS_BUTTON (child)) {
				button = child;
				break;
			}
		}
	}

	if (button) {
		g_printerr ("gui-test:   (toolbar button for %s)\n", name);
		gtk_button_clicked (GTK_BUTTON (button));
	} else {
		g_printerr ("gui-test:   (activating action %s)\n", name);
		gtk_action_activate (a);
	}
}

static void
gt_do_click (WBCGtk *wbcg, const GtTarget *t, const GtClickOpts *o)
{
	guint mask = gt_button_mask (o->button);
	int i;

	if (t->kind == GT_ACTION) {
		if (o->button != 1 || o->clicks != 1 || o->state || o->down || o->up)
			gt_fail ("Options do not apply to actions");
		gt_click_action (wbcg, t->action);
		return;
	}

	if (o->up) {
		if (!gt.held.active)
			gt_fail ("No button is held");
		if (gt.held.button != o->button)
			gt_fail ("Button %u is held, not %u",
				 gt.held.button, o->button);
		gt_send_pointer (t, GDK_BUTTON_RELEASE, o->button,
				 o->state | gt.held.state | mask);
		gt.held.active = FALSE;
		return;
	}

	if (gt.held.active)
		gt_fail ("A button is already held; use Click[up] first");

	for (i = 1; i <= o->clicks; i++) {
		gt_send_pointer (t, GDK_BUTTON_PRESS, o->button, o->state);
		if (i == 2)
			gt_send_pointer (t, GDK_2BUTTON_PRESS, o->button, o->state);
		else if (i == 3)
			gt_send_pointer (t, GDK_3BUTTON_PRESS, o->button, o->state);

		if (o->down) {
			gt.held.active = TRUE;
			gt.held.button = o->button;
			gt.held.state = o->state;
			return;
		}
		gt_send_pointer (t, GDK_BUTTON_RELEASE, o->button,
				 o->state | mask);
	}
}

/* ------------------------------------------------------------------------- */
/* Command implementations */

static void
gt_cmd_click (WBCGtk *wbcg, char **opts, const char **w)
{
	GtClickOpts o;
	GtTarget t;

	gt_parse_options (opts, &o, TRUE);
	gt_resolve (wbcg, w, &t);
	gt_do_click (wbcg, &t, &o);
	gt_target_clear (&t);
}

static void
gt_cmd_move (WBCGtk *wbcg, char **opts, const char **w)
{
	GtClickOpts o;
	GtTarget t;
	guint state;

	gt_parse_options (opts, &o, FALSE);
	gt_resolve (wbcg, w, &t);
	if (t.kind == GT_ACTION)
		gt_fail ("Cannot move to an action");

	state = o.state;
	if (gt.held.active)
		state |= gt.held.state | gt_button_mask (gt.held.button);
	gt_send_pointer (&t, GDK_MOTION_NOTIFY, 0, state);
	gt_target_clear (&t);
}

static void
gt_cmd_select (WBCGtk *wbcg, const char **w)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	GnmRange r;
	GtClickOpts o;
	GtTarget t;
	GnmCellPos pos;

	if (gt_nwords (w) != 1)
		gt_fail ("Select takes one range");
	if (!range_parse (&r, w[0], gnm_sheet_get_size (sheet))) {
		if (!gt_parse_cell (w[0], sheet, &pos))
			gt_fail ("Cannot parse range %s", w[0]);
		range_init_cellpos (&r, &pos);
	}

	gt_parse_options (NULL, &o, TRUE);
	gt_cell_like_target (wbcg, r.start.col, r.start.row, "The cell", &t);
	gt_do_click (wbcg, &t, &o);
	if (!range_is_singleton (&r)) {
		o.state = GDK_SHIFT_MASK;
		gt_cell_like_target (wbcg, r.end.col, r.end.row, "The cell", &t);
		gt_do_click (wbcg, &t, &o);
	}
}

static void
gt_cmd_press (WBCGtk *wbcg, GPtrArray *toks)
{
	guint i;

	for (i = 0; i < toks->len; i++) {
		GtTok *t = g_ptr_array_index (toks, i);
		const char *s;

		if (!t->text) {
			gt_key (wbcg, t->keyval, t->mods);
			continue;
		}

		for (s = t->text; *s; s = g_utf8_next_char (s)) {
			gunichar c = g_utf8_get_char (s);
			if (g_unichar_iscntrl (c))
				gt_fail ("Control character in text; use a [key]");
			gt_key (wbcg, gdk_unicode_to_keyval (c), 0);
		}
	}
}

static void
gt_cmd_expect (WBCGtk *wbcg, const char **w, gboolean entry)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	char *expected;
	GnmCellPos pos;
	GnmCell *cell;
	char *actual;

	if (gt_nwords (w) < 1)
		gt_fail ("Expect what?");
	if (!gt_parse_cell (w[0], sheet, &pos))
		gt_fail ("Cannot parse cell %s", w[0]);
	expected = gt_join (w, 1, "");

	cell = sheet_cell_get (sheet, pos.col, pos.row);
	if (!cell)
		actual = g_strdup ("");
	else if (entry)
		actual = gnm_cell_get_entered_text (cell);
	else
		actual = gnm_cell_get_rendered_text (cell);

	if (strcmp (actual, expected) != 0)
		gt_fail ("%s: expected \"%s\", got \"%s\"", w[0], expected, actual);

	g_free (actual);
	g_free (expected);
}

static void
gt_cmd_expect_selection (WBCGtk *wbcg, const char **w)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	char *expected = gt_join (w, 0, "");
	char *actual;

	if (!scg)
		gt_fail ("No sheet");
	actual = selection_to_string (scg_view (scg), FALSE);
	if (strcmp (actual, expected) != 0)
		gt_fail ("Selection: expected \"%s\", got \"%s\"", expected, actual);
	g_free (actual);
	g_free (expected);
}

static void
gt_cmd_expect_sheet (WBCGtk *wbcg, const char **w)
{
	char *expected = gt_join (w, 0, "");
	const char *actual = wbcg_cur_sheet (wbcg)->name_unquoted;

	if (strcmp (actual, expected) != 0)
		gt_fail ("Sheet: expected \"%s\", got \"%s\"", expected, actual);
	g_free (expected);
}

static void
gt_cmd_save (WBCGtk *wbcg, const char **w)
{
	const char *file = w[0];
	const char *id = file ? w[1] : NULL;
	GOFileSaver *fs;
	char *uri;
	WorkbookView *wbv = wb_control_view (GNM_WBC (wbcg));

	if (!file || gt_nwords (w) > 2)
		gt_fail ("Save takes a file name and optionally a saver id");
	if (wbcg_is_editing (wbcg))
		gt_fail ("Cannot save while editing a cell");

	fs = id ? go_file_saver_for_id (id) : go_file_saver_for_file_name (file);
	if (!fs)
		fs = go_file_saver_for_id ("Gnumeric_XmlIO:sax");
	if (!fs)
		gt_fail ("No saver for %s", file);

	uri = go_filename_to_uri (file);
	if (!workbook_view_save_as (wbv, fs, uri, GO_CMD_CONTEXT (wbcg)))
		gt_fail ("Saving %s failed", file);
	g_free (uri);
}

/* ------------------------------------------------------------------------- */

static void
gt_finish (void)
{
	GList *l, *wbs;

	if (gt.held.active)
		gt_fail ("The script ended with mouse button %u held",
			 gt.held.button);

	g_printerr ("gui-test: done\n");
	fflush (stderr);

	/*
	 * Close all windows the way the user would, but without the "save
	 * changes?" question.  The last one to go makes the main loop exit.
	 */
	wbs = g_list_copy (gnm_app_workbook_list ());
	for (l = wbs; l; l = l->next)
		go_doc_set_dirty (GO_DOC (l->data), FALSE);
	for (l = wbs; l; l = l->next) {
		Workbook *wb = l->data;
		WORKBOOK_FOREACH_CONTROL (wb, wbv, wbc, {
			if (GNM_IS_WBC_GTK (wbc))
				(void)wbc_gtk_close (WBC_GTK (wbc));
		});
	}
	g_list_free (wbs);
}

/*
 * Split "Click[right,shift] A1" into the command, the options and the rest.
 * Returns FALSE for an empty line.
 */
static gboolean
gt_split_command (char *line, char **cmd, char ***opts, char **rest)
{
	char *p = line;

	*opts = NULL;
	*cmd = p;
	while (*p && !g_ascii_isspace (*p) && *p != '[')
		p++;

	if (*p == '[') {
		char *e = strchr (p + 1, ']');
		if (!e)
			gt_fail ("Unterminated [ in command");
		*p = 0;
		*e = 0;
		*opts = g_strsplit (p + 1, ",", -1);
		{
			char **o;
			for (o = *opts; *o; o++)
				g_strstrip (*o);
		}
		p = e + 1;
		if (*p && !g_ascii_isspace (*p))
			gt_fail ("Unexpected text after the options");
	} else if (*p) {
		*p++ = 0;
	}

	while (g_ascii_isspace (*p))
		p++;
	*rest = p;
	return **cmd != 0;
}

static gboolean
cb_step (G_GNUC_UNUSED gpointer data)
{
	WBCGtk *wbcg;
	GtkWidget *top;
	char *line, *cmd, *rest;
	char **opts;
	GPtrArray *toks;
	const char **w;
	gboolean is_press;

	wbcg = gt_wbcg ();
	if (!wbcg || !gtk_widget_get_mapped (GTK_WIDGET (wbcg_toplevel (wbcg)))) {
		gt_schedule (20);
		return FALSE;
	}
	top = GTK_WIDGET (wbcg_toplevel (wbcg));

	if (!gt.started) {
		GdkWindow *win = gtk_widget_get_window (top);
		GdkEvent *fe;

		gt.started = TRUE;
		gnm_conf_set_core_gui_editing_autocomplete (FALSE);

		/*
		 * There might not be a window manager to give us focus, so
		 * pretend that it did.
		 */
		fe = gdk_event_new (GDK_FOCUS_CHANGE);
		fe->focus_change.window = g_object_ref (win);
		fe->focus_change.send_event = TRUE;
		fe->focus_change.in = TRUE;
		gdk_event_set_device (fe, gt_keyboard (win));
		gtk_main_do_event (fe);
		gdk_event_free (fe);
		wbcg_focus_cur_scg (wbcg);
		gt_schedule (0);
		return FALSE;
	}

	if (gt.next >= gt.lines->len) {
		gt_finish ();
		return FALSE;
	}

	gt.cur = gt.next++;
	line = g_strstrip (g_strdup (g_ptr_array_index (gt.lines, gt.cur)));
	if (!*line || gt_is_comment (line)) {
		g_free (line);
		gt_schedule (0);
		return FALSE;
	}
	g_printerr ("gui-test: %u: %s\n", gt.cur + 1, line);

	gt_split_command (line, &cmd, &opts, &rest);
	is_press = g_ascii_strcasecmp (cmd, "Press") == 0;
	toks = gt_tokenize (rest, is_press);
	w = is_press ? NULL : gt_words (toks);

	if (opts && opts[0] &&
	    g_ascii_strcasecmp (cmd, "Click") != 0 &&
	    g_ascii_strcasecmp (cmd, "Move") != 0)
		gt_fail ("%s takes no options", cmd);

	if (g_ascii_strcasecmp (cmd, "Click") == 0)
		gt_cmd_click (wbcg, opts, w);
	else if (g_ascii_strcasecmp (cmd, "Move") == 0)
		gt_cmd_move (wbcg, opts, w);
	else if (g_ascii_strcasecmp (cmd, "Select") == 0)
		gt_cmd_select (wbcg, w);
	else if (is_press)
		gt_cmd_press (wbcg, toks);
	else if (g_ascii_strcasecmp (cmd, "Expect") == 0)
		gt_cmd_expect (wbcg, w, FALSE);
	else if (g_ascii_strcasecmp (cmd, "ExpectEntry") == 0)
		gt_cmd_expect (wbcg, w, TRUE);
	else if (g_ascii_strcasecmp (cmd, "ExpectSelection") == 0)
		gt_cmd_expect_selection (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectSheet") == 0)
		gt_cmd_expect_sheet (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "Save") == 0)
		gt_cmd_save (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "Echo") == 0) {
		char *s = gt_join (w, 0, " ");
		g_printerr ("%s\n", s);
		g_free (s);
	} else if (g_ascii_strcasecmp (cmd, "Sleep") == 0) {
		guint ms = w[0] ? (guint)strtoul (w[0], NULL, 10) : 0;
		g_free (w);
		g_ptr_array_free (toks, TRUE);
		g_strfreev (opts);
		g_free (line);
		gt_schedule (ms ? ms : 1);
		return FALSE;
	} else if (g_ascii_strcasecmp (cmd, "Quit") == 0) {
		g_free (w);
		g_ptr_array_free (toks, TRUE);
		g_strfreev (opts);
		g_free (line);
		gt_finish ();
		return FALSE;
	} else
		gt_fail ("Unknown command %s", cmd);

	g_free (w);
	g_ptr_array_free (toks, TRUE);
	g_strfreev (opts);
	g_free (line);
	gt_schedule (0);
	return FALSE;
}

static void
gt_schedule (guint delay_ms)
{
	if (delay_ms == 0)
		g_idle_add_full (G_PRIORITY_LOW, cb_step, NULL, NULL);
	else
		g_timeout_add_full (G_PRIORITY_LOW, delay_ms, cb_step, NULL, NULL);
}

/* ------------------------------------------------------------------------- */

void
gnm_gui_debug_start (void)
{
	const char *fn, *tmo;
	char *contents = NULL;
	gsize len = 0;
	GError *err = NULL;
	char **lines;
	int i;

	if (!gnm_debug_flag ("gui-test"))
		return;

	fn = g_getenv ("GNM_GUI_TEST_SCRIPT");
	if (!fn) {
		g_printerr ("gui-test: GNM_GUI_TEST_SCRIPT is not set\n");
		exit (1);
	}

	if (strcmp (fn, "-") == 0) {
		GIOChannel *ch = g_io_channel_unix_new (0);
		g_io_channel_set_encoding (ch, NULL, NULL);
		g_io_channel_read_to_end (ch, &contents, &len, &err);
		g_io_channel_unref (ch);
	} else
		g_file_get_contents (fn, &contents, &len, &err);
	if (err) {
		g_printerr ("gui-test: cannot read script: %s\n", err->message);
		exit (1);
	}

	gt.lines = g_ptr_array_new_with_free_func (g_free);
	lines = g_strsplit (contents, "\n", -1);
	for (i = 0; lines[i]; i++)
		g_ptr_array_add (gt.lines, g_strdup (lines[i]));
	g_strfreev (lines);
	g_free (contents);

	tmo = g_getenv ("GNM_GUI_TEST_TIMEOUT");
	g_timeout_add_seconds (tmo ? (guint)atoi (tmo) : 60, cb_timeout, NULL);

	gt_schedule (0);
}
