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
 * can say Expect A1 "two words".  Only Press and Type give [ any meaning.
 *
 * TARGETS (what to click)
 *
 *   A1                a cell
 *   row 42            the header of a row
 *   column AZ         the header of a column  ("col" also works)
 *   column-divider AZ the divider after column AZ in the header
 *   row-divider 42    the divider after row 42 in the header
 *   split-divider col the split handle to the left of the horizontal
 *   split-divider row scrollbar, or the one above the vertical one.
 *                     Drag from it to split the view.
 *   split-divider col AZ
 *   split-divider row 42
 *                     the point on that handle where a drag has to end
 *                     for the split to fall after column AZ or row 42.
 *   comment B1        the comment indicator in the corner of a cell
 *   fill-handle       the autofill drag handle at the corner of the
 *                     selection
 *   selection-border  the frame of the selection; drag it to move the
 *                     selection (hold Control to copy)
 *   object-handle DIR a resize handle of the selected object; DIR is one
 *                     of N, NE, E, SE, S, SW, W, NW.  Drag from it to
 *                     resize the object.
 *   page NAME         the tab of the notebook page labelled NAME, e.g.
 *                     page Alignment
 *   select-all        the select-all button where the headers meet
 *   tab "Sheet2"      the tab of a sheet.  "tab 2" picks the second
 *                     sheet, not the second visible tab, unless there
 *                     is a sheet named 2.
 *   widget NAME       a named widget in the dialog that is open, or in
 *                     the main window, e.g. widget "ok_button".  NAME is
 *                     the GtkBuilder id, the widget name, or the tooltip.
 *                     A "->" path looks inside a widget, e.g.
 *                     widget "sheet-tab-background" -> "arrow".
 *   treecell T V R C  the cell in the tree view named T, at the 1-based
 *                     row R of the rows it shows (children of a collapsed
 *                     row do not count), in the column titled C.  If R is
 *                     not a number, it is the row whose cell in column C
 *                     matches it the way MenuSelect matches menu items.
 *                     Mnemonic underscores in C are ignored.
 *
 * The pixel position of a sheet target is computed from the sheet geometry.
 * The script never mentions pixels.  A sheet target that is scrolled out of
 * view is scrolled into view first.
 *
 * COMMANDS THAT INTERACT WITH THE GUI
 *
 *   Click[options] TARGET   Send mouse events to the target.
 *      left right middle    Which button.  Left is the default.
 *      double triple        Several clicks.  A double click is press,
 *                           release, press, release.
 *      shift ctrl alt       Hold a modifier while clicking.
 *      async                Send the click from an idle, so that the commands
 *                           after it run even when the click blocks in a
 *                           main loop of its own, as the buttons that
 *                           open a modal dialog do.  Widgets only.
 *      down                 Only press, and keep holding the button.
 *      up                   Only release the button held by "down".
 *
 *   Move[options] TARGET    Move the pointer there.  The button held with
 *                           Click[down] stays held, so this is how to drag.
 *                           Takes shift, ctrl and alt.
 *
 *   Select A3:A10           Click the first cell, shift-click the last.
 *
 *   SetState VALUE WIDGET   Set the named toggle button or check menu
 *                           item on or off, or choose the combo box item
 *                           whose label matches VALUE.  VALUE is on or off
 *                           for a toggle; quote it when it contains spaces
 *                           for a combo box.
 *
 *   Press[async] ARG...     Send the keys from an idle, so that the commands
 *                           after it run even when a key opens a modal
 *                           dialog, such as the error notice for an edit
 *                           of part of an array.
 *
 *   Press ARG...            Send key events.  "Type" is a synonym.  Plain
 *                           text and quoted strings are typed character by
 *                           character.  [spec] is a single key, written the
 *                           way GTK writes accelerators, so the names are
 *                           GDK's:
 *                           [Return] [Escape] [Page_Up] [space]
 *                           [<Control>c] [<Control><Shift>Tab].
 *                           An unknown key name is an error, so use
 *                           [bracketleft] to type a bracket, or quote it.
 *                           Use "a b" or [space] to type a space.
 *
 *   Action NAME [VALUE]     Invoke a named action.  The toolbar button is
 *                           clicked if there is one, else the action is
 *                           activated.  The combo actions take a value:
 *                           BorderSelector an element id, ColorBack and
 *                           ColorFore a color.
 *
 *   ActionAsync NAME        Like Action, but run the action from an idle,
 *                           so that the commands after it run even when
 *                           the action blocks in a main loop of its own
 *                           (as the modal file dialogs do).
 *
 *   MenuSelect PATH         Activate the leaf item given by PATH in the
 *                           currently open menu, or in the menu bar when
 *                           none is open.  PATH is a list of item texts
 *                           separated by "->"; each text must match exactly
 *                           one item, an exact match beating an ambiguous
 *                           substring, and mnemonic underscores are
 *                           ignored.  For example:
 *                           MenuSelect "Column" -> "Auto Fit Width".
 *                           Submenus are walked without being opened and
 *                           an open menu is closed afterwards.
 *
 *   CancelDialog            Cancel the open dialog by sending it a delete
 *                           event, the way its window close button would.
 *                           When a modal dialog, such as an error notice, is
 *                           open on top of another, it is the one cancelled,
 *                           and the one that widget names are looked up in.
 *
 *   Pages                   Select every page of the open dialog's
 *                           notebook in turn, checking that each is shown.
 *
 * COMMANDS THAT VERIFY CURRENT STATE
 *
 *   Expect A2 13            Check the rendered text of a cell.  The cell is
 *                           redrawn first, so this sees what is on screen.
 *   ExpectEntry A2 =A1+1    Check the entered text of a cell.
 *   ExpectComment A2 text   Check the text of a cell's comment.  An empty
 *                           string checks that the cell has no comment.
 *   ExpectComment !A2       Check that the cell has no comment.
 *   ExpectVisible A2        Check that a cell is visible on screen.
 *   ExpectVisible !A2       Check that it is not.
 *   ExpectOverflow A2       Check that a cell shows hash marks (###).
 *   ExpectOverflow !A2      Check that it does not.
 *   ExpectSelection A1:B3   Check the selection, as the name box shows it.
 *   ExpectSheet Sheet2      Check the name of the current sheet.
 *   ExpectDialog yes|no     Check that a dialog is open, or that no dialog
 *                           is open.
 *
 * OTHER COMMANDS
 *
 *   ExpectFail Start [TEXT] The commands that follow may fail: a failure
 *                           prints a message and the script goes on with
 *                           the next line.  TEXT, when given, must be part
 *                           of the failure message to satisfy Verify.
 *   ExpectFail Verify       Check that a failure was caught since the
 *                           Start, or the previous Verify, and give up if
 *                           none was.
 *   ExpectFail Stop         Stop expecting failures.
 *
 *   Save out.gnumeric [saver-id]
 *                           Save without going through a dialog.  The saver
 *                           comes from the file name unless given.
 *   WaitFor NAME            Wait until a condition holds.  NAME is one of
 *                           pane-drag-handler: a drag of the split handle
 *                           has taken effect, which the sheet does 250ms
 *                           after the handle stopped moving; dialog: a
 *                           dialog that a command can work on is open;
 *                           no-dialog: no such dialog is open.
 *   Sleep 100               Pause (milliseconds).
 *   Echo some text          Print the arguments, separated by spaces.
 *   Quit                    End the script (implicit at the end).
 *
 * Every command is executed from a low priority idle handler, so all
 * pending redraws, recalculations and so on will have been dealt with
 * before the next step.  Outside an ExpectFail region the first failing
 * command prints a message and makes gnumeric exit with status 1.  It is
 * also an error to end the script with a mouse button still held, or
 * with an ExpectFail region still open.  GNM_GUI_TEST_TIMEOUT (seconds,
 * default 60) puts an upper limit on the run, exit status 2.
 */

#include <widgets/gnm-expr-entry.h>
#include <gnumeric-config.h>
#include <gnumeric.h>
#include <gui-debug.h>

#include <application.h>
#include <cell.h>
#include <rendered-value.h>
#include <gnumeric-conf.h>
#include <gutils.h>
#include <gui-file.h>
#include <item-bar.h>
#include <parse-util.h>
#include <ranges.h>
#include <selection.h>
#include <sheet.h>
#include <sheet-object-cell-comment.h>
#include <sheet-control-gui.h>
#include <sheet-control-gui-priv.h>
#include <sheet-object-impl.h>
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
#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#endif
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

	/* Where the paned of a split-divider drag was when the drag
	 * started; GtkPaned moves it by the pointer's offset.  */
	struct {
		gboolean active;
		GtkPaned *paned;
		gdouble pos;
	} split_drag;

	/* The window for later Press/Type commands, or NULL for the main
	 * window.  Set by clicking a widget in a dialog.  */
	GtkWidget *key_window;

	/* The open ExpectFail region, if any.  */
	gboolean  expect_fail;
	guint     expect_fail_count;	/* failures seen */
	guint     expect_fail_matched;	/* failures that match the text */
	char     *expect_fail_text;	/* NULL: any failure will do */
} GuiTest;

static GuiTest gt;

/* ------------------------------------------------------------------------- */

static void gt_schedule (guint delay_ms);
static gboolean wait_for_redraw (GtkWidget *widget);

static gboolean
gt_fail (const char *fmt, ...) G_GNUC_PRINTF (1, 2);
static void
gt_fail_fatal (const char *fmt, ...) G_GNUC_PRINTF (1, 2) G_GNUC_NORETURN;

/* Record a failure.  Inside an ExpectFail region this returns FALSE so
 * that the caller can pass it on with "return gt_fail (...)"; outside
 * one it prints and exits.  */
static gboolean
gt_fail (const char *fmt, ...)
{
	va_list args;
	char *msg;

	va_start (args, fmt);
	msg = g_strdup_vprintf (fmt, args);
	va_end (args);

	if (gt.expect_fail) {
		if (gt.expect_fail_text == NULL ||
		    strstr (msg, gt.expect_fail_text) != NULL)
			gt.expect_fail_matched++;
		gt.expect_fail_count++;
		g_printerr ("gui-test: line %u: expected FAIL: %s\n",
			    gt.cur + 1, msg);
		g_free (msg);
		fflush (stderr);
		return FALSE;
	}

	g_printerr ("gui-test: line %u: FAIL: %s\n", gt.cur + 1, msg);
	g_free (msg);
	fflush (stderr);
	exit (1);
}

/* A failure that ends the run even inside an ExpectFail region.  */
static void
gt_fail_fatal (const char *fmt, ...)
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
gt_time (GdkWindow *win)
{
#ifdef GDK_WINDOWING_X11
	/*
	 * The X server ignores timestamps in its future, and its clock
	 * cannot be read without a round trip.  Use the server's own time
	 * for synthetic events so that they are accepted, e.g. when a
	 * selection is claimed during one.
	 */
	if (GDK_IS_X11_WINDOW (win))
		return gdk_x11_get_server_time (win);
#endif
	return GDK_CURRENT_TIME;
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
	ev->key.time = gt_time (win);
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

/* Send later key events to WINDOW, or NULL for the main window.  */
static void
gt_set_key_window (GtkWidget *window)
{
	if (gt.key_window != NULL)
		g_object_remove_weak_pointer (G_OBJECT (gt.key_window),
					      (gpointer *)&gt.key_window);
	gt.key_window = window;
	if (window != NULL)
		g_object_add_weak_pointer (G_OBJECT (window),
					   (gpointer *)&gt.key_window);
}

/* Where the next key event goes: the window of the last clicked widget,
 * or the main window.  A key may destroy that widget, so ask again for
 * the release event.  */
static GtkWidget *
gt_key_target (WBCGtk *wbcg)
{
	return gt.key_window != NULL
		? gt.key_window : GTK_WIDGET (wbcg_toplevel (wbcg));
}

static void
gt_key (WBCGtk *wbcg, guint keyval, guint state)
{
	gt_send_key_event (gt_key_target (wbcg), keyval, state, TRUE);
	gt_send_key_event (gt_key_target (wbcg), keyval, state, FALSE);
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
		gt_fail_fatal ("Unterminated [ in key specification");
	spec = g_strndup (p + 1, e - (p + 1));
	if (!gt_parse_keyspec (spec, keyval, mods))
		gt_fail_fatal ("Unknown key [%s]", spec);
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
				gt_fail_fatal ("Unterminated quoted string");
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
			gt_fail_fatal ("A [key] only makes sense for Press");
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

typedef enum {
	GT_CELL, GT_HEADER, GT_SELECT_ALL, GT_TAB, GT_COMMENT, GT_FILL_HANDLE,
	GT_SELECTION, GT_OBJECT_HANDLE, GT_PAGE, GT_WIDGET, GT_SPLIT_DIVIDER
} GtKind;

typedef struct {
	GtKind kind;
	GtkWidget *widget;	/* the widget that gets the event */
	GdkWindow *window;	/* the window the event claims to be in */
	gboolean via_main;	/* gtk_main_do_event, or gtk_widget_event */
	double x, y;		/* in window coordinates */
} GtTarget;

static void
gt_target_clear (GtTarget *t)
{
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

/*
 * Pixel position, along one axis in canvas coordinates, of the far edge
 * of column or row IDX in PANE.  FALSE if it is not shown in that pane.
 */
static gboolean
gt_axis_divider (SheetControlGUI *scg, GnmPane *pane, gboolean is_col, int idx,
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
		ci->size_pixels;
	return TRUE;
}

/* Canvas to window coordinates.  An RTL canvas is mirrored.  */
static void
gt_canvas_to_window (GocCanvas *c, double *x, double *y)
{
	*x -= c->scroll_x1 * c->pixels_per_unit;
	*y -= c->scroll_y1 * c->pixels_per_unit;

	if (c->direction == GOC_DIRECTION_RTL)
		*x = c->width - *x;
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

/* Find a pane whose header shows the divider after column/row IDX.  */
static gboolean
gt_find_divider_in_panes (SheetControlGUI *scg, gboolean is_col, int idx,
			  GtTarget *t)
{
	int i;

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		double x, y;

		if (!pane)
			continue;

		if (is_col) {
			GocCanvas *c = pane->col.canvas;
			int ind, h;
			if (!c || !gt_axis_divider (scg, pane, TRUE, idx, &x))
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
			if (!c || !gt_axis_divider (scg, pane, FALSE, idx, &y))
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

/* The divider after IDX, in the column or row header.  */
static gboolean
gt_divider_target (WBCGtk *wbcg, gboolean is_col, int idx, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);

	if (!scg)
		return gt_fail ("No sheet");

	if (gt_find_divider_in_panes (scg, is_col, idx, t))
		return TRUE;

	/* Scroll it into view and let the panes catch up. */
	gnm_sheet_view_make_cell_visible (scg_view (scg),
					  is_col ? idx : 0,
					  is_col ? 0 : idx, TRUE);
	gt_flush_events ();
	if (!gt_find_divider_in_panes (scg, is_col, idx, t)) {
		return gt_fail ("The %s divider is not visible",
			 is_col ? "column" : "row");
	}
	return TRUE;
}

/*
 * The split handle: to the left of the horizontal scrollbar (is_col) or
 * above the vertical one.  Without NAME it points at the middle of the
 * handle, which is where a drag from it starts and ends.  With NAME it
 * points where a drag has to end for the split to fall at the far edge
 * of column or row NAME.
 */
static gboolean
gt_split_divider_target (WBCGtk *wbcg, gboolean is_col, const char *name,
			 GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	SheetView *sv;
	GtkPaned *paned;
	GtkWidget *canvas;
	GdkWindow *win;
	GtkAllocation a, pa;
	GnmPane *pane;
	GnmCellPos pos;
	double x = 0, y = 0, here;
	char *cell;
	gboolean ok;
	int hs, min_pos, max_pos;

	if (!scg)
		return gt_fail ("No sheet");

	paned = is_col ? scg->hpane : scg->vpane;
	win = gtk_paned_get_handle_window (paned);
	if (win == NULL)
		return gt_fail ("The split divider is not visible");

	gtk_widget_style_get (GTK_WIDGET (paned), "handle-size", &hs, NULL);
	t->kind = GT_SPLIT_DIVIDER;
	t->window = win;
	t->via_main = TRUE;

	if (name == NULL) {
		/* Grab the middle of the handle.  Let a pending layout
		 * finish so that the geometry matches the position.  */
		wait_for_redraw (GTK_WIDGET (paned));
		gt.split_drag.active = TRUE;
		gt.split_drag.paned = paned;
		gt.split_drag.pos = gtk_paned_get_position (paned);
		t->x = is_col ? hs / 2.0 : gdk_window_get_width (win) / 2.0;
		t->y = is_col ? gdk_window_get_height (win) / 2.0 : hs / 2.0;
		return TRUE;
	}

	sv = scg_view (scg);
	cell = is_col ? g_strconcat (name, "1", NULL)
		      : g_strconcat ("A", name, NULL);
	ok = gt_parse_cell (cell, scg_sheet (scg), &pos);
	g_free (cell);
	if (!ok)
		return gt_fail ("Bad %s %s", is_col ? "column" : "row", name);

	/* The boundary lies in the frozen strip when it is left of or
	 * above the split that is already there.  */
	pane = scg->pane[0];
	if (gnm_sheet_view_is_frozen (sv)) {
		if (is_col && scg->pane[1] != NULL &&
		    pos.col < sv->unfrozen_top_left.col)
			pane = scg->pane[1];
		if (!is_col && scg->pane[3] != NULL &&
		    pos.row < sv->unfrozen_top_left.row)
			pane = scg->pane[3];
	}

	if (is_col) {
		if (!gt_axis_divider (scg, pane, TRUE, pos.col, &x))
			return gt_fail ("Column %s is not visible", name);
		canvas = GTK_WIDGET (pane->col.canvas);
	} else {
		if (!gt_axis_divider (scg, pane, FALSE, pos.row, &y))
			return gt_fail ("Row %s is not visible", name);
		canvas = GTK_WIDGET (pane->row.canvas);
	}
	gt_canvas_to_window (GOC_CANVAS (canvas), &x, &y);
	gtk_widget_get_allocation (canvas, &a);
	gtk_widget_get_allocation (GTK_WIDGET (paned), &pa);

	/* The canvas and the paned share a parent, so taking the paned's
	 * origin off gives the coordinates the paned itself works in.  */
	x += a.x - pa.x;
	y += a.y - pa.y;

	/* A drag moves the paned by the distance the pointer moved, so
	 * the event belongs at the boundary less the position the paned
	 * started the drag at.  */
	here = gt.split_drag.active && gt.split_drag.paned == paned
		? gt.split_drag.pos : gtk_paned_get_position (paned);
	g_object_get (G_OBJECT (paned), "min-position", &min_pos,
		      "max-position", &max_pos, NULL);
	if (is_col) {
		if (x - hs / 2.0 < min_pos || x - hs / 2.0 > max_pos)
			return gt_fail ("The split cannot be dragged to column %s",
					name);
		t->x = x - here;
		t->y = gdk_window_get_height (win) / 2.0;
	} else {
		if (y - hs / 2.0 < min_pos || y - hs / 2.0 > max_pos)
			return gt_fail ("The split cannot be dragged to row %s",
					name);
		t->x = gdk_window_get_width (win) / 2.0;
		t->y = y - here;
	}
	return TRUE;
}

/* COL and ROW as above.  Scrolls into view if need be. */
static gboolean
gt_cell_like_target (WBCGtk *wbcg, int col, int row, const char *what,
		     GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);

	if (!scg)
		return gt_fail ("No sheet");

	if (gt_find_in_panes (scg, col, row, t))
		return TRUE;

	/* Scroll it into view and let the panes catch up. */
	gnm_sheet_view_make_cell_visible (scg_view (scg),
					  MAX (col, 0), MAX (row, 0), TRUE);
	gt_flush_events ();
	if (!gt_find_in_panes (scg, col, row, t))
		return gt_fail ("%s is not visible", what);
	return TRUE;
}

/* Find a pane showing the comment indicator for CC.  */
static gboolean
gt_find_comment_in_panes (SheetControlGUI *scg, GnmComment *cc, GtTarget *t)
{
	int i;

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		SheetObjectView *sov;
		GocItem *item;
		GocCanvas *c;
		double x0, y0, x1, y1, ppu;

		if (!pane)
			continue;

		sov = sheet_object_get_view (GNM_SO (cc),
					     (SheetObjectViewContainer *) pane);
		if (sov == NULL)
			continue;
		item = sheet_object_view_get_item (sov);
		if (item == NULL || !goc_item_is_visible (item))
			continue;

		goc_item_get_bounds (item, &x0, &y0, &x1, &y1);
		if (x1 <= x0 || y1 <= y0)
			continue;

		/* The indicator is a triangle in a corner of its box.  Aim
		 * inside the triangle, not at the centre of the box.  */
		c = GOC_CANVAS (pane);
		ppu = c->pixels_per_unit;
		t->kind = GT_COMMENT;
		gt_set_canvas_target (t, c,
				      (x0 + 3. * x1) / 4. * ppu,
				      (3. * y0 + y1) / 4. * ppu);
		return TRUE;
	}
	return FALSE;
}

/* The comment indicator of a cell.  Scrolls it into view if need be.  */
static gboolean
gt_comment_target (WBCGtk *wbcg, const char *name, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	Sheet *sheet;
	GnmCellPos pos;
	GnmComment *cc;

	if (!scg)
		return gt_fail ("No sheet");
	sheet = scg_sheet (scg);
	if (!gt_parse_cell (name, sheet, &pos))
		return gt_fail ("Cannot parse cell %s", name);

	cc = sheet_get_comment (sheet, &pos);
	if (cc == NULL)
		return gt_fail ("Cell %s has no comment", name);

	if (gt_find_comment_in_panes (scg, cc, t))
		return TRUE;

	/* Scroll it into view and let the panes catch up. */
	gnm_sheet_view_make_cell_visible (scg_view (scg), pos.col, pos.row, TRUE);
	gt_flush_events ();
	if (!gt_find_comment_in_panes (scg, cc, t))
		return gt_fail ("The comment indicator of %s is not visible", name);
	return TRUE;
}

/* Point T at the center of WIDGET, whatever kind of target it is.  */
static gboolean
gt_point_target (GtkWidget *widget, GtKind kind, GtTarget *t)
{
	GtkWidget *window_widget = NULL;
	GtkAllocation a;
	GdkWindow *win;
	int x, y;

	gtk_widget_get_allocation (widget, &a);

	/* A layout puts what it shows in a window of its own; an event
	 * meant for that belongs to the bin window, not to the widget's
	 * outer window.  */
	if (GTK_IS_LAYOUT (widget)) {
		win = gtk_layout_get_bin_window (GTK_LAYOUT (widget));
		if (win != NULL) {
			t->kind = kind;
			t->widget = widget;
			t->window = win;
			t->via_main = FALSE;
			t->x = a.width / 2;
			t->y = a.height / 2;
			return TRUE;
		}
	}

	win = gtk_widget_get_window (widget);
	if (win == NULL)
		return gt_fail ("The widget has no window");

	/* The coordinates must be in the coordinate system of the widget
	 * that owns WIN, which need not be WIDGET itself.  */
	gdk_window_get_user_data (win, (gpointer *)&window_widget);
	if (window_widget == NULL)
		window_widget = gtk_widget_get_toplevel (widget);

	if (!gtk_widget_translate_coordinates (widget, window_widget,
					       a.width / 2, a.height / 2,
					       &x, &y)) {
		return gt_fail ("Cannot locate the widget");
	}

	t->kind = kind;
	t->widget = widget;
	t->window = win;
	t->via_main = FALSE;
	t->x = x;
	t->y = y;
	return TRUE;
}

static gboolean
gt_tab_target (WBCGtk *wbcg, const char *name, GtTarget *t)
{
	SheetControlGUI *scg = NULL;
	GtkWidget *nb = GTK_WIDGET (wbcg->bnotebook);
	GtkWidget *label;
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
		return gt_fail ("No tab %s", name);

	label = scg->label;
	if (!gtk_widget_get_child_visible (label) ||
	    !gtk_widget_get_mapped (label))
		wait_for_redraw (nb);
	if (!gtk_widget_get_child_visible (label) ||
	    !gtk_widget_get_mapped (label)) {
		return gt_fail ("Tab %s is not visible", name);
	}

	/* Click the label so that its context menu works too.  */
	return gt_point_target (label, GT_TAB, t);
}

static gboolean
gt_select_all_target (WBCGtk *wbcg, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	GtkWidget *w;
	GtkAllocation a;

	if (!scg || !scg->select_all_btn)
		return gt_fail ("No select-all button");
	w = scg->select_all_btn;
	if (!gtk_widget_get_mapped (w))
		return gt_fail ("The select-all button is not visible");

	gtk_widget_get_allocation (w, &a);
	t->kind = GT_SELECT_ALL;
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
	return TRUE;
}

/* The autofill drag handle at the corner of the selection.  */
static gboolean
gt_fill_handle_target (WBCGtk *wbcg, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	SheetView *sv;
	GnmRange const *sel;
	GnmPane *pane0;
	int i;

	if (!scg)
		return gt_fail ("No sheet");
	sv = scg_view (scg);
	sel = selection_first_range (sv, NULL, NULL);
	if (sel == NULL)
		return gt_fail ("No selection");
	pane0 = scg_pane (scg, 0);

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		GnmItemCursor *ic;
		GocCanvas *c;
		double x0, y0, x1, y1, ppu;
		gboolean at_top;

		if (!pane)
			continue;
		ic = pane->cursor.std;
		if (ic == NULL || !goc_item_is_visible (GOC_ITEM (ic)))
			continue;

		/* The same choice of handle placement as item_cursor_draw.  */
		if (sel->end.row <= pane->last_full.row)
			at_top = FALSE;
		else if ((pane->index == 2 || pane->index == 3) && pane0 &&
			 sel->end.row >= pane0->first.row &&
			 sel->end.row <= pane0->last_full.row)
			at_top = FALSE;
		else if (sel->start.row < pane->first.row)
			continue;
		else
			at_top = TRUE;

		c = GOC_CANVAS (pane);
		ppu = c->pixels_per_unit;
		goc_item_get_bounds (GOC_ITEM (ic), &x0, &y0, &x1, &y1);

		/* item_cursor_in_drag_handle: the handle sits
		 * AUTO_HANDLE_WIDTH from the corner of the bounds, which
		 * already leave room for it.  */
		t->kind = GT_FILL_HANDLE;
		gt_set_canvas_target
			(t, c,
			 (c->direction == GOC_DIRECTION_RTL ? x0 : x1) * ppu +
			 (c->direction == GOC_DIRECTION_RTL ? 2 : -2),
			 (at_top ? y0 : y1) * ppu + (at_top ? 2 : -2));
		return TRUE;
	}
	return gt_fail ("The fill handle is not visible");
}

/* A point on the frame of the selection, away from the fill handle.  */
static gboolean
gt_selection_border_target (WBCGtk *wbcg, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	int i;

	if (!scg)
		return gt_fail ("No sheet");

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		GnmItemCursor *ic;
		GocCanvas *c;
		double x0, y0, x1, y1, ppu;

		if (!pane)
			continue;
		ic = pane->cursor.std;
		if (ic == NULL || !goc_item_is_visible (GOC_ITEM (ic)))
			continue;
		goc_item_get_bounds (GOC_ITEM (ic), &x0, &y0, &x1, &y1);
		if (x1 <= x0 || y1 <= y0)
			continue;

		/* The middle of the top edge, a little inside.  */
		c = GOC_CANVAS (pane);
		ppu = c->pixels_per_unit;
		t->kind = GT_SELECTION;
		gt_set_canvas_target (t, c, (x0 + x1) / 2 * ppu, y0 * ppu + 3);
		return TRUE;
	}
	return gt_fail ("The selection frame is not visible");
}

/* Map a compass point to the control point index used by
 * gnm_pane_object_update_bbox: 0=NW, 1=N, 2=NE, 3=W, 4=E, 5=SW, 6=S,
 * 7=SE.  */
static int
gt_object_handle_index (const char *name)
{
	static const char * const names[] = {
		"NW", "N", "NE", "W", "E", "SW", "S", "SE"
	};
	unsigned i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
		if (g_ascii_strcasecmp (name, names[i]) == 0)
			return (int)i;
	return -1;
}

/* One of the resize handles of the selected object.  */
static gboolean
gt_object_handle_target (WBCGtk *wbcg, const char *dir, GtTarget *t)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	GHashTableIter iter;
	gpointer key, value;
	SheetObject *so;
	int idx, i;

	idx = gt_object_handle_index (dir);
	if (idx < 0)
		return gt_fail ("Unknown object handle \"%s\"", dir);
	if (scg == NULL)
		return gt_fail ("No sheet");
	if (scg->selected_objects == NULL ||
	    g_hash_table_size (scg->selected_objects) == 0)
		return gt_fail ("No object is selected");

	g_hash_table_iter_init (&iter, scg->selected_objects);
	if (!g_hash_table_iter_next (&iter, &key, &value))
		return gt_fail ("No object is selected");
	so = key;

	for (i = 0; i < 4; i++) {
		GnmPane *pane = scg_pane (scg, i);
		GocItem **ctrl_pts;
		GocItem *item;
		GocCanvas *canvas;
		double x0, y0, x1, y1, ppu;

		if (pane == NULL)
			continue;
		ctrl_pts = g_hash_table_lookup (pane->drag.ctrl_pts, so);
		if (ctrl_pts == NULL)
			continue;
		item = ctrl_pts[idx];
		if (item == NULL || !goc_item_is_visible (item))
			continue;

		goc_item_get_bounds (item, &x0, &y0, &x1, &y1);
		canvas = GOC_CANVAS (pane);
		ppu = canvas->pixels_per_unit;
		t->kind = GT_OBJECT_HANDLE;
		gt_set_canvas_target (t, canvas,
				      (x0 + x1) / 2 * ppu,
				      (y0 + y1) / 2 * ppu);
		return TRUE;
	}

	return gt_fail ("The object's %s handle is not visible", dir);
}

/* The first notebook in or under W.  */
static GtkNotebook *
gt_find_notebook (GtkWidget *w)
{
	GList *children, *l;

	if (GTK_IS_NOTEBOOK (w))
		return GTK_NOTEBOOK (w);
	if (!GTK_IS_CONTAINER (w))
		return NULL;
	children = gtk_container_get_children (GTK_CONTAINER (w));
	for (l = children; l != NULL; l = l->next) {
		GtkNotebook *nb = gt_find_notebook (l->data);
		if (nb != NULL) {
			g_list_free (children);
			return nb;
		}
	}
	g_list_free (children);
	return NULL;
}

/* Point T at the tab labelled NAME of the first notebook with such a page
 * found in W or below it.  The notebook itself gets the event.  */
static gboolean
gt_find_notebook_page (GtkWidget *w, const char *name, GtTarget *t)
{
	GList *children, *l;

	if (GTK_IS_NOTEBOOK (w)) {
		GtkNotebook *nb = GTK_NOTEBOOK (w);
		int i, n = gtk_notebook_get_n_pages (nb);

		for (i = 0; i < n; i++) {
			GtkWidget *page = gtk_notebook_get_nth_page (nb, i);
			GtkWidget *label = gtk_notebook_get_tab_label (nb, page);
			const char *text = GTK_IS_LABEL (label)
				? gtk_label_get_text (GTK_LABEL (label)) : NULL;

			if (text != NULL && g_ascii_strcasecmp (text, name) == 0) {
				GtkAllocation a, na;

				gtk_widget_get_allocation (label, &a);
				gtk_widget_get_allocation (w, &na);
				t->kind = GT_PAGE;
				t->widget = w;
				t->window = gtk_widget_get_window (w);
				t->via_main = FALSE;
				t->x = a.x + a.width / 2 - na.x;
				t->y = a.y + a.height / 2 - na.y;
				return TRUE;
			}
		}
	}

	if (!GTK_IS_CONTAINER (w))
		return FALSE;
	children = gtk_container_get_children (GTK_CONTAINER (w));
	for (l = children; l != NULL; l = l->next)
		if (gt_find_notebook_page (l->data, name, t)) {
			g_list_free (children);
			return TRUE;
		}
	g_list_free (children);
	return FALSE;
}

/* The tab of a notebook page, in the current dialog when there is one.  */
static gboolean
gt_page_target (WBCGtk *wbcg, const char *name, GtTarget *t)
{
	GtkWidget *main_window = wbcg != NULL
		? GTK_WIDGET (wbcg_toplevel (wbcg)) : NULL;
	GtkWidget *guru = wbcg != NULL ? wbcg_get_guru (wbcg) : NULL;
	GList *toplevels, *l;

	if (guru != NULL && gt_find_notebook_page (guru, name, t))
		return TRUE;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		GtkWidget *w = GTK_WIDGET (l->data);
		if (w != main_window && w != guru &&
		    gtk_widget_get_visible (w) &&
		    gt_find_notebook_page (w, name, t)) {
			g_list_free (toplevels);
			return TRUE;
		}
	}
	g_list_free (toplevels);

	if (main_window != NULL && gt_find_notebook_page (main_window, name, t))
		return TRUE;

	return gt_fail ("No notebook page named \"%s\"", name);
}

/* Does W match NAME by the GtkBuilder id or by the widget name?  */
static gboolean
gt_widget_name_matches (GtkWidget *w, const char *name)
{
	const char *id = GTK_IS_BUILDABLE (w)
		? gtk_buildable_get_name (GTK_BUILDABLE (w)) : NULL;

	return g_strcmp0 (id, name) == 0 ||
		g_strcmp0 (gtk_widget_get_name (w), name) == 0;
}

/* Collect the widgets in W named NAME: the GtkBuilder id, the widget
 * name (UIManager toolbars), or the tooltip (colour palette swatches).  */
static void
gt_collect_named_widget (GtkWidget *w, const char *name, GPtrArray *matches)
{
	GList *children, *l;

	{
		char *tip = gtk_widget_get_tooltip_text (w);
		gboolean named = gt_widget_name_matches (w, name) ||
			g_strcmp0 (tip, name) == 0;
		g_free (tip);
		if (named)
			g_ptr_array_add (matches, w);
	}

	if (!GTK_IS_CONTAINER (w))
		return;
	children = gtk_container_get_children (GTK_CONTAINER (w));
	for (l = children; l != NULL; l = l->next)
		gt_collect_named_widget (l->data, name, matches);
	g_list_free (children);
}

/* Drop matches that are inside another match, so that a name that is
 * used for both a widget and something inside it resolves to the widget.  */
static void
gt_drop_nested_matches (GPtrArray *matches)
{
	guint i, j;

	for (i = 0; i < matches->len; ) {
		GtkWidget *w = g_ptr_array_index (matches, i);
		gboolean nested = FALSE;

		for (j = 0; j < matches->len; j++) {
			if (i != j &&
			    gtk_widget_is_ancestor (w, g_ptr_array_index (matches, j))) {
				nested = TRUE;
				break;
			}
		}
		if (nested)
			g_ptr_array_remove_index (matches, i);
		else
			i++;
	}
}

/* The named widget of the dialog attached to the workbook, of any other
 * open dialog, or of the main window.  */
static GtkWidget *
gt_named_widget (WBCGtk *wbcg, const char *name)
{
	GPtrArray *matches = g_ptr_array_new ();
	GtkWidget *main_window = wbcg != NULL ? GTK_WIDGET (wbcg_toplevel (wbcg)) : NULL;
	GtkWidget *guru = wbcg != NULL ? wbcg_get_guru (wbcg) : NULL;
	GList *toplevels, *l;
	GtkWidget *widget;

	/* Prefer the dialog in progress, then any other dialog, then the
	 * main window.  */
	if (guru != NULL)
		gt_collect_named_widget (guru, name, matches);

	if (matches->len == 0) {
		toplevels = gtk_window_list_toplevels ();
		for (l = toplevels; l != NULL; l = l->next) {
			GtkWidget *w = GTK_WIDGET (l->data);
			if (w != main_window && w != guru &&
			    gtk_widget_get_visible (w))
				gt_collect_named_widget (w, name, matches);
		}
		g_list_free (toplevels);
	}

	if (matches->len == 0 && main_window != NULL)
		gt_collect_named_widget (main_window, name, matches);

	/* Prefer a match by name over one by tooltip only.  */
	if (matches->len > 1) {
		guint i;
		gboolean strong = FALSE;

		for (i = 0; i < matches->len; i++)
			if (gt_widget_name_matches (g_ptr_array_index (matches, i),
						    name)) {
				strong = TRUE;
				break;
			}
		if (strong) {
			for (i = 0; i < matches->len; ) {
				if (gt_widget_name_matches (g_ptr_array_index (matches, i),
							    name))
					i++;
				else
					g_ptr_array_remove_index (matches, i);
			}
		}
	}

	gt_drop_nested_matches (matches);

	if (matches->len == 0) {
		g_ptr_array_free (matches, TRUE);
		gt_fail ("No widget named \"%s\"", name);
		return NULL;
	}
	if (matches->len > 1) {
		g_ptr_array_free (matches, TRUE);
		gt_fail ("Widget name \"%s\" is ambiguous", name);
		return NULL;
	}
	widget = g_ptr_array_index (matches, 0);
	g_ptr_array_free (matches, TRUE);
	return widget;
}

/* A named descendant of PARENT.  */
static GtkWidget *
gt_child_widget (GtkWidget *parent, const char *name)
{
	GPtrArray *matches = g_ptr_array_new ();
	GtkWidget *widget;

	gt_collect_named_widget (parent, name, matches);
	gt_drop_nested_matches (matches);
	if (matches->len == 0) {
		g_ptr_array_free (matches, TRUE);
		gt_fail ("No widget named \"%s\" in the %s", name,
			 G_OBJECT_TYPE_NAME (parent));
		return NULL;
	}
	if (matches->len > 1) {
		g_ptr_array_free (matches, TRUE);
		gt_fail ("Widget name \"%s\" is ambiguous", name);
		return NULL;
	}
	widget = g_ptr_array_index (matches, 0);
	g_ptr_array_free (matches, TRUE);
	return widget;
}

static gboolean
gt_widget_target (WBCGtk *wbcg, const char **w, guint n, GtTarget *t)
{
	GtkWidget *widget = gt_named_widget (wbcg, w[0]);
	guint i = 1;

	if (widget == NULL)
		return FALSE;

	while (i < n) {
		if (i + 1 >= n || strcmp (w[i], "->") != 0)
			return gt_fail ("Cannot make sense of the widget target");
		widget = gt_child_widget (widget, w[i + 1]);
		if (widget == NULL)
			return FALSE;
		i += 2;
	}

	if (!gtk_widget_get_mapped (widget)) {
		gt_flush_events ();
		if (!gtk_widget_get_mapped (widget))
			return gt_fail ("Widget \"%s\" is not visible", w[0]);
	}
	if (!gtk_widget_is_sensitive (widget))
		return gt_fail ("Widget \"%s\" is not sensitive", w[0]);

	return gt_point_target (widget, GT_WIDGET, t);
}

/* The GtkTreePath of the ROWth (1-based) visible row of TV.  Children of
 * a collapsed row do not count.  */
static GtkTreePath *
gt_tree_view_visible_path (GtkTreeView *tv, long row)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tv);
	GtkTreePath *path = gtk_tree_path_new_first ();
	long n = 0;

	while (path != NULL) {
		GtkTreeIter iter;

		if (!gtk_tree_model_get_iter (model, &iter, path)) {
			gtk_tree_path_free (path);
			return NULL;
		}

		if (++n == row)
			return path;

		/* Depth-first: first child when expanded, else the next
		 * sibling, else up and on to the next sibling there.  */
		if (gtk_tree_view_row_expanded (tv, path)) {
			GtkTreeIter child;
			if (gtk_tree_model_iter_children (model, &child, &iter)) {
				gtk_tree_path_down (path);
				continue;
			}
		}

		if (gtk_tree_model_iter_next (model, &iter)) {
			gtk_tree_path_next (path);
			continue;
		}

		for (;;) {
			if (!gtk_tree_path_up (path) ||
			    gtk_tree_path_get_depth (path) == 0) {
				gtk_tree_path_free (path);
				return NULL;
			}
			if (gtk_tree_model_get_iter (model, &iter, path) &&
			    gtk_tree_model_iter_next (model, &iter)) {
				gtk_tree_path_next (path);
				break;
			}
		}
	}
	return NULL;
}

/* The model column that COLUMN displays as text, or -1.  */
static gint
gt_column_text_column (GtkTreeViewColumn *column)
{
	GtkCellArea *area = gtk_cell_layout_get_area (GTK_CELL_LAYOUT (column));
	GList *cells, *l;
	gint res = -1;

	if (area == NULL)
		return -1;
	cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (column));
	for (l = cells; l != NULL; l = l->next) {
		if (GTK_IS_CELL_RENDERER_TEXT (l->data)) {
			gint c = gtk_cell_area_attribute_get_column
				(area, GTK_CELL_RENDERER (l->data), "text");
			if (c >= 0) {
				res = c;
				break;
			}
		}
	}
	g_list_free (cells);
	return res;
}

/* Does the tree column titled TITLE match NAME?  Mnemonic underscores
 * are ignored, the way MenuSelect ignores them.  */
static gboolean
gt_column_title_matches (const char *title, const char *name)
{
	if (title == NULL)
		return FALSE;
	if (strcmp (title, name) == 0)
		return TRUE;
	for (; *title; title++) {
		if (*title == '_') {
			if (title[1] == '_')
				title++;	/* A literal underscore.  */
			else
				continue;	/* A mnemonic marker.  */
		}
		if (*name != *title)
			return FALSE;
		name++;
	}
	return *name == 0;
}

/* The path of the visible row of TV whose text in model column MODEL_COLUMN
 * matches NEEDLE the way MenuSelect matches menu items, or NULL.  When
 * several rows match and none exactly, *CANDIDATES gets their texts.  */
static GtkTreePath *
gt_tree_view_find_row (GtkTreeView *tv, gint model_column, const char *needle,
		       char **candidates)
{
	GtkTreeModel *model = gtk_tree_view_get_model (tv);
	GtkTreePath *path, *match = NULL;
	GString *found = NULL;
	char *folded;
	gboolean exact = FALSE;
	guint nmatch = 0;

	if (candidates != NULL)
		*candidates = NULL;
	if (model == NULL)
		return NULL;

	folded = g_utf8_casefold (needle, -1);
	path = gtk_tree_path_new_first ();
	while (path != NULL) {
		GtkTreeIter iter;
		GValue value = G_VALUE_INIT;
		char *text = NULL;

		if (!gtk_tree_model_get_iter (model, &iter, path)) {
			gtk_tree_path_free (path);
			path = NULL;
			break;
		}

		gtk_tree_model_get_value (model, &iter, model_column, &value);
		if (G_VALUE_HOLDS_STRING (&value))
			text = g_value_dup_string (&value);
		g_value_unset (&value);

		if (text != NULL) {
			char *folded_text = g_utf8_casefold (text, -1);

			if (strstr (folded_text, folded) != NULL) {
				nmatch++;
				if (match == NULL)
					match = gtk_tree_path_copy (path);
				if (strcmp (folded_text, folded) == 0) {
					exact = TRUE;
					gtk_tree_path_free (match);
					match = gtk_tree_path_copy (path);
				}
				if (found == NULL)
					found = g_string_new (text);
				else {
					g_string_append (found, "\", \"");
					g_string_append (found, text);
				}
			}
			g_free (folded_text);
		}
		g_free (text);

		if (exact)
			break;

		/* Depth-first: first child when expanded, else the next
		 * sibling, else up and on to the next sibling there.  */
		if (gtk_tree_view_row_expanded (tv, path)) {
			GtkTreeIter child;
			if (gtk_tree_model_iter_children (model, &child, &iter)) {
				gtk_tree_path_down (path);
				continue;
			}
		}
		if (gtk_tree_model_iter_next (model, &iter)) {
			gtk_tree_path_next (path);
			continue;
		}
		for (;;) {
			if (!gtk_tree_path_up (path) ||
			    gtk_tree_path_get_depth (path) == 0) {
				gtk_tree_path_free (path);
				path = NULL;
				break;
			}
			if (gtk_tree_model_get_iter (model, &iter, path) &&
			    gtk_tree_model_iter_next (model, &iter)) {
				gtk_tree_path_next (path);
				break;
			}
		}
	}
	if (path != NULL)
		gtk_tree_path_free (path);
	g_free (folded);

	if (!exact && nmatch > 1) {
		/* Ambiguous, and no exact match to settle it.  */
		if (candidates != NULL)
			*candidates = g_string_free (found, FALSE);
		else
			g_string_free (found, TRUE);
		gtk_tree_path_free (match);
		return NULL;
	}
	if (found != NULL)
		g_string_free (found, TRUE);
	return match;
}

/* A cell in the tree view named WIDGET_NAME: the 1-based visible row ROW,
 * or the visible row whose cell in column COLUMN_NAME matches ROW as text,
 * in the column whose title is COLUMN_NAME.  */
static gboolean
gt_treecell_target (WBCGtk *wbcg, const char *widget_name, const char *row_str,
		    const char *column_name, GtTarget *t)
{
	GtkWidget *w = gt_named_widget (wbcg, widget_name);
	GtkTreeView *tv;
	GtkTreeViewColumn *column = NULL;
	GtkTreePath *path;
	GdkRectangle rect;
	GList *columns, *l;
	GdkRectangle vis;
	GdkWindow *win;
	char *end;
	long row;
	gboolean numeric;

	if (w == NULL)
		return FALSE;
	if (*row_str == 0)
		return gt_fail ("Bad tree row \"%s\"", row_str);
	if (!GTK_IS_TREE_VIEW (w))
		return gt_fail ("\"%s\" is not a tree view", widget_name);
	tv = GTK_TREE_VIEW (w);

	row = strtol (row_str, &end, 10);
	numeric = (*end == 0 && row >= 1);

	columns = gtk_tree_view_get_columns (tv);
	for (l = columns; l != NULL; l = l->next) {
		if (gt_column_title_matches
		    (gtk_tree_view_column_get_title (l->data), column_name)) {
			column = l->data;
			break;
		}
	}
	g_list_free (columns);
	if (column == NULL)
		return gt_fail ("No column \"%s\" in \"%s\"", column_name, widget_name);

	/* A tree view that was shown after the dialog opened may not
	 * have been allocated yet.  */
	if (gtk_widget_get_allocated_width (w) <= 1 ||
	    gtk_widget_get_allocated_height (w) <= 1) {
		wait_for_redraw (w);
		gt_flush_events ();
	}

	if (numeric) {
		path = gt_tree_view_visible_path (tv, row);
		if (path == NULL)
			return gt_fail ("The tree has no row %s", row_str);
	} else {
		gint model_column = gt_column_text_column (column);
		char *candidates = NULL;

		if (model_column < 0)
			return gt_fail ("Column \"%s\" has no text", column_name);
		path = gt_tree_view_find_row (tv, model_column, row_str, &candidates);
		if (path == NULL) {
			if (candidates != NULL) {
				gt_fail ("Tree row \"%s\" is ambiguous: \"%s\"",
					 row_str, candidates);
				g_free (candidates);
			} else
				gt_fail ("No tree row matching \"%s\" in column \"%s\"",
					 row_str, column_name);
			return FALSE;
		}
	}
	gtk_tree_view_scroll_to_cell (tv, path, column, FALSE, 0, 0);
	gt_flush_events ();
	gtk_tree_view_get_background_area (tv, path, column, &rect);
	gtk_tree_view_get_visible_rect (tv, &vis);

	/* The tree view does not always move a row that is selected but
	 * outside the view; scroll it there ourselves.  */
	if (rect.y < vis.y || rect.y + rect.height > vis.y + vis.height) {
		GtkAdjustment *vadj = gtk_scrollable_get_vadjustment
			(GTK_SCROLLABLE (tv));
		gtk_adjustment_set_value (vadj, rect.y +
					  gtk_adjustment_get_value (vadj));
		gt_flush_events ();
		gtk_tree_view_get_background_area (tv, path, column, &rect);
		gtk_tree_view_get_visible_rect (tv, &vis);
	}
	gtk_tree_path_free (path);

	win = gtk_tree_view_get_bin_window (tv);
	if (win == NULL || rect.width <= 0 || rect.height <= 0 ||
	    rect.y < vis.y || rect.y + rect.height > vis.y + vis.height) {
		return gt_fail ("The cell at row %s is not visible", row_str);
	}

	/* The coordinates are relative to the bin window.  */
	t->kind = GT_WIDGET;
	t->widget = w;
	t->window = win;
	t->via_main = FALSE;
	t->x = rect.x + rect.width / 2;
	t->y = rect.y + rect.height / 2;
	return TRUE;
}

/* Turn the arguments W (from index 0) into a target. */
static gboolean
gt_resolve (WBCGtk *wbcg, const char **w, GtTarget *t)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	GnmCellPos pos;
	guint n = gt_nwords (w);

	memset (t, 0, sizeof *t);
	if (n == 0)
		return gt_fail ("Missing target");

	if (n == 1 && gt_parse_cell (w[0], sheet, &pos)) {
		return gt_cell_like_target (wbcg, pos.col, pos.row,
					    cellpos_as_string (&pos), t);
	} else if (n == 2 && (g_ascii_strcasecmp (w[0], "column") == 0 ||
			      g_ascii_strcasecmp (w[0], "col") == 0)) {
		char *cell = g_strconcat (w[1], "1", NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			return gt_fail ("Bad column %s", w[1]);
		return gt_cell_like_target (wbcg, pos.col, -1, "The column header", t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "row") == 0) {
		char *cell = g_strconcat ("A", w[1], NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			return gt_fail ("Bad row %s", w[1]);
		return gt_cell_like_target (wbcg, -1, pos.row, "The row header", t);
	} else if (n == 2 && (g_ascii_strcasecmp (w[0], "column-divider") == 0 ||
			      g_ascii_strcasecmp (w[0], "col-divider") == 0)) {
		char *cell = g_strconcat (w[1], "1", NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			return gt_fail ("Bad column %s", w[1]);
		return gt_divider_target (wbcg, TRUE, pos.col, t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "row-divider") == 0) {
		char *cell = g_strconcat ("A", w[1], NULL);
		gboolean ok = gt_parse_cell (cell, sheet, &pos);
		g_free (cell);
		if (!ok)
			return gt_fail ("Bad row %s", w[1]);
		return gt_divider_target (wbcg, FALSE, pos.row, t);
	} else if ((n == 2 || n == 3) &&
		   g_ascii_strcasecmp (w[0], "split-divider") == 0 &&
		   (g_ascii_strcasecmp (w[1], "column") == 0 ||
		    g_ascii_strcasecmp (w[1], "col") == 0)) {
		return gt_split_divider_target (wbcg, TRUE, n == 3 ? w[2] : NULL, t);
	} else if ((n == 2 || n == 3) &&
		   g_ascii_strcasecmp (w[0], "split-divider") == 0 &&
		   g_ascii_strcasecmp (w[1], "row") == 0) {
		return gt_split_divider_target (wbcg, FALSE, n == 3 ? w[2] : NULL, t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "comment") == 0) {
		return gt_comment_target (wbcg, w[1], t);
	} else if (n == 1 && g_ascii_strcasecmp (w[0], "fill-handle") == 0) {
		return gt_fill_handle_target (wbcg, t);
	} else if (n == 1 && g_ascii_strcasecmp (w[0], "selection-border") == 0) {
		return gt_selection_border_target (wbcg, t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "object-handle") == 0) {
		return gt_object_handle_target (wbcg, w[1], t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "page") == 0) {
		return gt_page_target (wbcg, w[1], t);
	} else if (n == 1 && g_ascii_strcasecmp (w[0], "select-all") == 0) {
		return gt_select_all_target (wbcg, t);
	} else if (n == 2 && g_ascii_strcasecmp (w[0], "tab") == 0) {
		return gt_tab_target (wbcg, w[1], t);
	} else if (n >= 2 && g_ascii_strcasecmp (w[0], "widget") == 0) {
		return gt_widget_target (wbcg, w + 1, n - 1, t);
	} else if (n == 4 && g_ascii_strcasecmp (w[0], "treecell") == 0) {
		return gt_treecell_target (wbcg, w[1], w[2], w[3], t);
	} else {
		char *s = gt_join (w, 0, " ");
		gt_fail ("Cannot make sense of target \"%s\"", s);
		g_free (s);
		return FALSE;
	}
	return TRUE;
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
		ev->motion.time = gt_time (win);
		ev->motion.x = t->x;
		ev->motion.y = t->y;
		ev->motion.x_root = t->x + ox;
		ev->motion.y_root = t->y + oy;
		ev->motion.state = state;
		ev->motion.is_hint = FALSE;
	} else {
		ev->button.window = g_object_ref (win);
		ev->button.send_event = TRUE;
		ev->button.time = gt_time (win);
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
	gboolean async;		/* click from an idle, don't wait for it */
} GtClickOpts;

static gboolean
gt_parse_options (char **opts, GtClickOpts *o, gboolean allow_buttons)
{
	char **p;

	o->button = 1;
	o->clicks = 1;
	o->state = 0;
	o->down = o->up = FALSE;
	o->async = FALSE;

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
			return gt_fail ("Unknown option [%s]", s);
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
		else if (g_ascii_strcasecmp (s, "async") == 0)
			o->async = TRUE;
		else
			return gt_fail ("Unknown option [%s]", s);
	}

	if (o->down && o->up)
		return gt_fail ("[down] and [up] do not go together");
	if ((o->down || o->up) && o->clicks != 1)
		return gt_fail ("[double] and [triple] need a complete click");
	if (o->async && (o->down || o->up))
		return gt_fail ("[async] needs a complete click");
	return TRUE;
}

/* The mapped toolbar button of ACT, if there is one.  */
static GtkWidget *
gt_action_button_proxy (GSList *proxies)
{
	GSList *l;

	for (l = proxies; l; l = l->next) {
		GtkWidget *w = l->data;
		GtkWidget *child;

		if (!GTK_IS_TOOL_ITEM (w) || !gtk_widget_get_mapped (w))
			continue;
		child = gtk_bin_get_child (GTK_BIN (w));
		if (GTK_IS_BUTTON (child))
			return child;
	}
	return NULL;
}

static gboolean
gt_do_action (WBCGtk *wbcg, const char *name)
{
	GtkAction *a = wbcg_find_action (wbcg, name);
	GSList *proxies, *l;
	GtkWidget *button;

	if (!a)
		return gt_fail ("No such action: %s", name);
	if (!gtk_action_is_sensitive (a))
		return gt_fail ("Action %s is not sensitive", name);

	proxies = gtk_action_get_proxies (a);
	button = gt_action_button_proxy (proxies);

	if (button == NULL) {
		/* A toolbar that has just changed zones may not have been
		 * laid out yet; drawing it settles that.  */
		for (l = proxies; l; l = l->next) {
			GtkWidget *w = l->data;
			GtkWidget *tb = GTK_IS_TOOL_ITEM (w)
				? gtk_widget_get_ancestor (w, GTK_TYPE_TOOLBAR)
				: NULL;
			if (tb != NULL && gtk_widget_get_mapped (tb)) {
				wait_for_redraw (tb);
				break;
			}
		}
		button = gt_action_button_proxy (proxies);
	}

	if (button) {
		g_printerr ("gui-test:   (toolbar button for %s)\n", name);
		gtk_button_clicked (GTK_BUTTON (button));
	} else {
		g_printerr ("gui-test:   (activating action %s)\n", name);
		gtk_action_activate (a);
	}
	return TRUE;
}

typedef struct {
	WBCGtk *wbcg;
	char *name;
} GtAction;

static gboolean
cb_action (gpointer data)
{
	GtAction *act = data;

	gt_do_action (act->wbcg, act->name);
	g_free (act->name);
	g_free (act);
	return FALSE;
}

/* Run the action from an idle, just above the script steps, so that the
 * commands after it run even if the action enters its own main loop.  */
static void
gt_schedule_action (WBCGtk *wbcg, const char *name)
{
	GtAction *act = g_new (GtAction, 1);

	act->wbcg = wbcg;
	act->name = g_strdup (name);
	g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, cb_action, act, NULL);
}

static gboolean
gt_do_click (const GtTarget *t, const GtClickOpts *o)
{
	guint mask = gt_button_mask (o->button);
	int i;

	if (o->up) {
		if (!gt.held.active)
			return gt_fail ("No button is held");
		if (gt.held.button != o->button) {
			return gt_fail ("Button %u is held, not %u",
				 gt.held.button, o->button);
		}
		gt_send_pointer (t, GDK_BUTTON_RELEASE, o->button,
				 o->state | gt.held.state | mask);
		gt.held.active = FALSE;
		if (t->kind == GT_SPLIT_DIVIDER)
			gt.split_drag.active = FALSE;
		return TRUE;
	}

	if (gt.held.active)
		return gt_fail ("A button is already held; use Click[up] first");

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
			return TRUE;
		}
		gt_send_pointer (t, GDK_BUTTON_RELEASE, o->button,
				 o->state | mask);
	}
	return TRUE;
}

typedef struct {
	GtTarget t;
	GtClickOpts o;
} GtAsyncClick;

static gboolean
cb_async_click (gpointer data)
{
	GtAsyncClick *ac = data;

	gt_do_click (&ac->t, &ac->o);
	g_object_unref (ac->t.widget);
	g_free (ac);
	return FALSE;
}

/* Click from an idle, just above the script steps, so that the commands
 * after it run even if the click enters a main loop of its own, as the
 * handlers of buttons that run a modal dialog do.  The target is a widget,
 * kept alive until the click has been sent.  */
static void
gt_schedule_click (const GtTarget *t, const GtClickOpts *o)
{
	GtAsyncClick *ac = g_new (GtAsyncClick, 1);

	ac->t = *t;
	ac->o = *o;
	g_object_ref (ac->t.widget);
	g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, cb_async_click, ac, NULL);
}

/* ------------------------------------------------------------------------- */
/* Command implementations */

static void
gt_cmd_click (WBCGtk *wbcg, char **opts, const char **w)
{
	GtClickOpts o;
	GtTarget t;

	if (!gt_parse_options (opts, &o, TRUE))
		return;
	if (!gt_resolve (wbcg, w, &t))
		return;

	/* Later key events belong to the widget's window, and give the
	 * widget the focus so that typing goes there.  */
	if (t.kind == GT_WIDGET) {
		if (GNM_EXPR_ENTRY_IS (t.widget))
			gnm_expr_entry_grab_focus (GNM_EXPR_ENTRY (t.widget), FALSE);
		else if (gtk_widget_get_can_focus (t.widget))
			gtk_widget_grab_focus (t.widget);
		gt_set_key_window (gtk_widget_get_toplevel (t.widget));
	} else
		gt_set_key_window (NULL);

	if (o.async) {
		if (t.kind != GT_WIDGET) {
			gt_fail ("[async] only works on widgets");
			return;
		}
		gt_schedule_click (&t, &o);
		gt_target_clear (&t);
		return;
	}

	if (!gt_do_click (&t, &o))
		return;

	/* After a sheet switch, wait for the new sheet to be drawn so
	 * that the next click sees the new pane geometry.  */
	if (t.kind == GT_TAB) {
		SheetControlGUI *scg = wbcg_cur_scg (wbcg);
		int i;
		for (i = 0; scg && i < 4; i++) {
			GnmPane *pane = scg_pane (scg, i);
			if (pane != NULL) {
				wait_for_redraw (GTK_WIDGET (pane));
				break;
			}
		}
	}

	gt_target_clear (&t);
}

static void
gt_cmd_action (WBCGtk *wbcg, const char **w, gboolean async)
{
	guint n = gt_nwords (w);
	GtkAction *a;

	if (n < 1) {
		gt_fail ("Action takes one name");
		return;
	}
	if (n > 2) {
		gt_fail ("Action takes at most one value");
		return;
	}

	if (n == 1) {
		if (async)
			gt_schedule_action (wbcg, w[0]);
		else
			gt_do_action (wbcg, w[0]);
		return;
	}

	a = wbcg_find_action (wbcg, w[0]);
	if (!a) {
		gt_fail ("No such action: %s", w[0]);
		return;
	}
	if (!gtk_action_is_sensitive (a)) {
		gt_fail ("Action %s is not sensitive", w[0]);
		return;
	}

	if (GO_IS_ACTION_COMBO_PIXMAPS (a)) {
		char *end;
		long id = strtol (w[1], &end, 10);

		if (*w[1] == 0 || *end != 0) {
			gt_fail ("Bad %s element: %s", w[0], w[1]);
			return;
		}
		go_action_combo_pixmaps_select_id
			(GO_ACTION_COMBO_PIXMAPS (a), (int)id);
		g_signal_emit_by_name (G_OBJECT (a), "combo-activate");
		return;
	}

	if (GO_IS_ACTION_COMBO_TEXT (a)) {
		go_action_combo_text_set_entry
			(GO_ACTION_COMBO_TEXT (a), w[1],
			 GO_ACTION_COMBO_SEARCH_FROM_TOP);
		gtk_action_activate (a);
		return;
	}

	if (GO_IS_ACTION_COMBO_COLOR (a)) {
		GOColor color;

		if (!go_color_from_str (w[1], &color)) {
			gt_fail ("Cannot parse color %s", w[1]);
			return;
		}
		go_action_combo_color_set_color
			(GO_ACTION_COMBO_COLOR (a), color);
		g_signal_emit_by_name (G_OBJECT (a), "combo-activate");
		return;
	}

	gt_fail ("%s takes no value", w[0]);
	return;
}

/* ------------------------------------------------------------------------- */
/* Menus */

static char *
gt_menu_text_plain (const char *text)
{
	GString *res = g_string_new (NULL);

	for (; *text != 0; text++) {
		if (*text != '_')
			g_string_append_c (res, *text);
		else if (text[1] == '_') {
			g_string_append_c (res, '_');
			text++;
		}
		/* Otherwise a mnemonic marker: drop it.  */
	}

	return g_string_free (res, FALSE);
}

static char *
gt_menu_item_text (GtkMenuItem *item)
{
	const char *label = gtk_menu_item_get_label (item);
	GtkWidget *child;

	if (label != NULL)
		return gt_menu_text_plain (label);

	child = gtk_bin_get_child (GTK_BIN (item));
	if (child != NULL && GTK_IS_LABEL (child))
		return gt_menu_text_plain (gtk_label_get_text (GTK_LABEL (child)));

	return NULL;
}

/* The currently open menu, if any.  A popped up menu holds the grab.  */
static GtkWidget *
gt_open_menu (void)
{
	GtkWidget *grab = gtk_grab_get_current ();

	if (grab != NULL && GTK_IS_MENU (grab) && gtk_widget_is_visible (grab))
		return grab;

	return NULL;
}

static GtkMenuItem *
gt_menu_find_item (GtkWidget *shell, const char *needle)
{
	GList *items, *l;
	GtkMenuItem *match = NULL, *exact = NULL;
	char *folded = g_utf8_casefold (needle, -1);
	char *candidates = NULL;
	int nmatch = 0;

	items = gtk_container_get_children (GTK_CONTAINER (shell));
	for (l = items; l != NULL; l = l->next) {
		GtkMenuItem *item = l->data;
		char *text, *folded_text;

		if (!GTK_IS_MENU_ITEM (item) ||
		    GTK_IS_SEPARATOR_MENU_ITEM (item) ||
		    !gtk_widget_get_visible (GTK_WIDGET (item)))
			continue;

		text = gt_menu_item_text (item);
		if (text == NULL)
			continue;
		folded_text = g_utf8_casefold (text, -1);
		if (strstr (folded_text, folded) != NULL) {
			if (nmatch == 0)
				match = item;
			if (exact == NULL && strcmp (folded_text, folded) == 0)
				exact = item;
			if (candidates == NULL)
				candidates = g_strdup (text);
			else {
				char *tmp = g_strconcat (candidates, "\", \"",
							 text, NULL);
				g_free (candidates);
				candidates = tmp;
			}
			nmatch++;
		}
		g_free (folded_text);
		g_free (text);
	}
	g_list_free (items);

	if (nmatch == 0) {
		gt_fail ("No menu item matching \"%s\"", needle);
		goto fail;
	}
	if (exact != NULL) {
		/* An exact match beats an ambiguous substring.  */
		match = exact;
	} else if (nmatch > 1) {
		gt_fail ("Menu item \"%s\" is ambiguous: \"%s\"",
			 needle, candidates);
		goto fail;
	}
	if (!gtk_widget_is_sensitive (GTK_WIDGET (match))) {
		char *text = gt_menu_item_text (match);
		gt_fail ("Menu item \"%s\" is not sensitive", text);
		g_free (text);
		goto fail;
	}

	{
		char *text = gt_menu_item_text (match);

		g_printerr ("gui-test:   (menu item \"%s\")\n", text);
		g_free (text);
	}

	g_free (candidates);
	g_free (folded);
	return match;

 fail:
	g_free (candidates);
	g_free (folded);
	return NULL;
}

static void
cb_menu_deactivated (G_GNUC_UNUSED GtkMenuShell *shell, gboolean *closed)
{
	*closed = TRUE;
}

static void
gt_cmd_menu_select (WBCGtk *wbcg, const char **w)
{
	GtkWidget *open_menu = gt_open_menu ();
	GtkWidget *shell = (open_menu != NULL) ? open_menu :
		gtk_ui_manager_get_widget (wbcg->ui, "/menubar");
	gboolean menu_closed = FALSE;
	gulong closed_id = 0;
	guint i = 0, n = gt_nwords (w);

	if (!GTK_IS_MENU_SHELL (shell)) {
		gt_fail ("No menu is open");
		return;
	}
	if (n == 0) {
		gt_fail ("MenuSelect takes a menu path");
		return;
	}

	if (open_menu != NULL)
		g_object_add_weak_pointer (G_OBJECT (open_menu),
					   (gpointer *)&open_menu);

	while (i < n) {
		GString *text = g_string_new (NULL);
		GtkMenuItem *item;
		GtkWidget *submenu;

		while (i < n && strcmp (w[i], "->") != 0) {
			if (text->len > 0)
				g_string_append_c (text, ' ');
			g_string_append (text, w[i++]);
		}
		if (text->len == 0) {
			gt_fail ("Empty menu path element");
			g_string_free (text, TRUE);
			return;
		}

		item = gt_menu_find_item (shell, text->str);
		if (item == NULL) {
			g_string_free (text, TRUE);
			return;
		}

		if (i >= n) {
			/* The last element is the one to activate.  */
			if (gtk_menu_item_get_submenu (item) != NULL) {
				gt_fail ("Menu item \"%s\" opens a submenu",
					 text->str);
				g_string_free (text, TRUE);
				return;
			}
			if (open_menu != NULL)
				closed_id = g_signal_connect (open_menu, "deactivate",
							      G_CALLBACK (cb_menu_deactivated),
							      &menu_closed);
			gtk_menu_item_activate (item);
			if (closed_id != 0 && open_menu != NULL)
				g_signal_handler_disconnect (open_menu, closed_id);
			g_string_free (text, TRUE);
			break;
		}
		i++;	/* Skip the arrow.  */
		if (i >= n) {
			gt_fail ("Menu path ends with ->");
			g_string_free (text, TRUE);
			return;
		}

		submenu = gtk_menu_item_get_submenu (item);
		if (submenu == NULL) {
			gt_fail ("Menu item \"%s\" has no submenu", text->str);
			g_string_free (text, TRUE);
			return;
		}
		shell = submenu;
		g_string_free (text, TRUE);
	}

	/* The command never opens menus of its own, but it may have been
	 * pointed at an open one.  A menu that the activation already
	 * closed must not be popped down again.  */
	if (open_menu != NULL) {
		g_object_remove_weak_pointer (G_OBJECT (open_menu),
					      (gpointer *)&open_menu);
		if (!menu_closed)
			gtk_menu_popdown (GTK_MENU (open_menu));
	}
}

static void
gt_cmd_move (WBCGtk *wbcg, char **opts, const char **w)
{
	GtClickOpts o;
	GtTarget t;
	guint state;

	if (!gt_parse_options (opts, &o, FALSE))
		return;
	if (!gt_resolve (wbcg, w, &t))
		return;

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

	if (gt_nwords (w) != 1) {
		gt_fail ("Select takes one range");
		return;
	}
	if (!range_parse (&r, w[0], gnm_sheet_get_size (sheet))) {
		if (!gt_parse_cell (w[0], sheet, &pos)) {
			gt_fail ("Cannot parse range %s", w[0]);
			return;
		}
		range_init_cellpos (&r, &pos);
	}

	if (!gt_parse_options (NULL, &o, TRUE))
		return;
	if (!gt_cell_like_target (wbcg, r.start.col, r.start.row, "The cell", &t) ||
	    !gt_do_click (&t, &o))
		return;
	if (!range_is_singleton (&r)) {
		o.state = GDK_SHIFT_MASK;
		if (!gt_cell_like_target (wbcg, r.end.col, r.end.row, "The cell", &t) ||
		    !gt_do_click (&t, &o))
			return;
	}
}

/* The model column that a combo box displays as text, or -1.  */
static gint
gt_combo_text_column (GtkComboBox *combo)
{
	GtkCellArea *area = gtk_cell_layout_get_area (GTK_CELL_LAYOUT (combo));
	GList *cells, *l;
	gint column = -1;

	if (area == NULL)
		return -1;
	cells = gtk_cell_layout_get_cells (GTK_CELL_LAYOUT (combo));
	for (l = cells; l != NULL; l = l->next) {
		if (GTK_IS_CELL_RENDERER_TEXT (l->data)) {
			gint c = gtk_cell_area_attribute_get_column
				(area, GTK_CELL_RENDERER (l->data), "text");
			if (c >= 0) {
				column = c;
				break;
			}
		}
	}
	g_list_free (cells);
	return column;
}

/* Choose the combo box item whose display text matches NEEDLE, the same
 * way MenuSelect matches menu items.  */
static gboolean
gt_combo_select (GtkComboBox *combo, const char *needle)
{
	GtkTreeModel *model = gtk_combo_box_get_model (combo);
	GtkTreeIter iter, match, exact;
	gboolean have_match = FALSE, have_exact = FALSE;
	char *folded, *candidates = NULL;
	gint column, nmatch = 0;

	if (model == NULL) {
		gt_fail ("The combo box has no model");
		return FALSE;
	}
	column = gt_combo_text_column (combo);
	if (column < 0)
		column = 0;

	folded = g_utf8_casefold (needle, -1);
	if (gtk_tree_model_get_iter_first (model, &iter)) {
		do {
			GValue value = G_VALUE_INIT;
			char *text = NULL, *folded_text;

			gtk_tree_model_get_value (model, &iter, column, &value);
			if (G_VALUE_HOLDS_STRING (&value))
				text = g_value_dup_string (&value);
			g_value_unset (&value);
			if (text == NULL)
				continue;

			folded_text = g_utf8_casefold (text, -1);
			if (strstr (folded_text, folded) != NULL) {
				if (!have_match) {
					match = iter;
					have_match = TRUE;
				}
				if (!have_exact &&
				    strcmp (folded_text, folded) == 0) {
					exact = iter;
					have_exact = TRUE;
				}
				if (candidates == NULL)
					candidates = g_strdup (text);
				else {
					char *tmp = g_strconcat (candidates,
								 "\", \"",
								 text, NULL);
					g_free (candidates);
					candidates = tmp;
				}
				nmatch++;
			}
			g_free (folded_text);
			g_free (text);
		} while (gtk_tree_model_iter_next (model, &iter));
	}

	if (nmatch == 0) {
		gt_fail ("No combo item matching \"%s\"", needle);
		g_free (candidates);
		g_free (folded);
		return FALSE;
	}
	if (have_exact)
		match = exact;
	else if (nmatch > 1) {
		gt_fail ("Combo item \"%s\" is ambiguous: \"%s\"",
			 needle, candidates);
		g_free (candidates);
		g_free (folded);
		return FALSE;
	}
	g_free (candidates);
	g_free (folded);

	gtk_combo_box_set_active_iter (combo, &match);
	{
		GValue value = G_VALUE_INIT;
		char *text = NULL;

		gtk_tree_model_get_value (model, &match, column, &value);
		if (G_VALUE_HOLDS_STRING (&value))
			text = g_value_dup_string (&value);
		g_value_unset (&value);
		g_printerr ("gui-test:   (combo item \"%s\")\n",
			    text != NULL ? text : "");
		g_free (text);
	}
	return TRUE;
}

/* Set a toggle's state, or a combo box's selected item; unlike a click
 * this lands on the wanted state whatever the state was.  The value comes
 * first: on or off for a toggle, the item's label for a combo box.  */
static void
gt_cmd_set_state (WBCGtk *wbcg, const char **w)
{
	GtTarget t;
	guint n = gt_nwords (w);
	const char *value;

	if (n < 2) {
		gt_fail ("SetState takes a value and a widget");
		return;
	}
	value = w[0];

	if (!gt_widget_target (wbcg, w + 1, n - 1, &t))
		return;

	if (GTK_IS_TOGGLE_BUTTON (t.widget) || GTK_IS_CHECK_MENU_ITEM (t.widget)) {
		gboolean on;

		if (g_ascii_strcasecmp (value, "on") == 0)
			on = TRUE;
		else if (g_ascii_strcasecmp (value, "off") == 0)
			on = FALSE;
		else {
			gt_fail ("SetState value for a toggle must be on or off");
			return;
		}

		if (GTK_IS_TOGGLE_BUTTON (t.widget))
			gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (t.widget), on);
		else
			gtk_check_menu_item_set_active (GTK_CHECK_MENU_ITEM (t.widget), on);
	} else if (GTK_IS_COMBO_BOX (t.widget))
		(void) gt_combo_select (GTK_COMBO_BOX (t.widget), value);
	else
		gt_fail ("Widget \"%s\" is not a toggle or combo box", w[1]);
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
			if (g_unichar_iscntrl (c)) {
				gt_fail ("Control character in text; use a [key]");
				return;
			}
			gt_key (wbcg, gdk_unicode_to_keyval (c), 0);
		}
	}
}

typedef struct {
	WBCGtk *wbcg;
	GPtrArray *toks;
} GtAsyncPress;

static gboolean
cb_async_press (gpointer data)
{
	GtAsyncPress *ap = data;

	gt_cmd_press (ap->wbcg, ap->toks);
	g_ptr_array_free (ap->toks, TRUE);
	g_free (ap);
	return FALSE;
}

/* Press[async]: send the keys from an idle, so that the commands after it
 * run even when a key opens a modal dialog, as a cell edit that is refused
 * with an error notice does.  Takes over the tokens.  */
static void
gt_schedule_press (WBCGtk *wbcg, GPtrArray *toks)
{
	GtAsyncPress *ap = g_new (GtAsyncPress, 1);

	ap->wbcg = wbcg;
	ap->toks = toks;
	g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, cb_async_press, ap, NULL);
}

/* The visible modal window, such as an error notice, if any.  It blocks
 * all the others, including a guru, so it is the one to work on.  */
static GtkWidget *
gt_modal_window (WBCGtk *wbcg)
{
	GtkWidget *main_window = wbcg != NULL
		? GTK_WIDGET (wbcg_toplevel (wbcg)) : NULL;
	GList *toplevels, *l;
	GtkWidget *res = NULL;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL && res == NULL; l = l->next) {
		GtkWidget *w = GTK_WIDGET (l->data);
		if (w != main_window && GTK_IS_DIALOG (w) &&
		    gtk_widget_get_visible (w) &&
		    gtk_window_get_modal (GTK_WINDOW (w)))
			res = w;
	}
	g_list_free (toplevels);
	return res;
}

/* The visible dialog that a command can work on, if any.  */
static GtkWidget *
gt_open_dialog (WBCGtk *wbcg)
{
	GtkWidget *main_window = wbcg != NULL
		? GTK_WIDGET (wbcg_toplevel (wbcg)) : NULL;
	GtkWidget *guru = wbcg != NULL ? wbcg_get_guru (wbcg) : NULL;
	GtkWidget *modal = gt_modal_window (wbcg);
	GList *toplevels, *l;

	if (modal != NULL)
		return modal;
	if (guru != NULL && gtk_widget_get_visible (guru))
		return guru;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		GtkWidget *w = GTK_WIDGET (l->data);
		if (GTK_IS_DIALOG (w) && w != main_window &&
		    gtk_widget_get_visible (w)) {
			g_list_free (toplevels);
			return w;
		}
	}
	g_list_free (toplevels);
	return NULL;
}

/* Show every tab of the current dialog's notebook in turn.  Each tab that
 * is visible must become the current page and complete a draw, so that a
 * smoke test cannot silently do nothing.  */
static void
gt_cmd_pages (WBCGtk *wbcg, const char **w)
{
	GtkWidget *dialog;
	GtkNotebook *nb;
	int i, n;

	if (gt_nwords (w) != 0) {
		gt_fail ("Pages takes no arguments");
		return;
	}

	dialog = gt_open_dialog (wbcg);
	if (dialog == NULL) {
		gt_fail ("No dialog");
		return;
	}

	nb = gt_find_notebook (dialog);
	if (nb == NULL)
		return;

	n = gtk_notebook_get_n_pages (nb);
	for (i = 0; i < n; i++) {
		GtkWidget *page = gtk_notebook_get_nth_page (nb, i);
		GtkWidget *label = gtk_notebook_get_tab_label (nb, page);

		if (gtk_notebook_get_show_tabs (nb)) {
			GtClickOpts o = { 1, 1, 0, FALSE, FALSE };
			GtTarget t;

			if (label == NULL || !gtk_widget_get_mapped (label))
				continue;
			if (!gt_point_target (label, GT_PAGE, &t))
				return;
			/* The notebook, not the label, handles a tab click.  */
			t.widget = GTK_WIDGET (nb);
			if (!gt_do_click (&t, &o))
				return;
		} else
			gtk_notebook_set_current_page (nb, i);
		gt_flush_events ();

		if (gtk_notebook_get_current_page (nb) != i) {
			gt_fail ("Page %d was not selected", i + 1);
			return;
		}
		if (!gtk_widget_get_mapped (page) ||
		    !wait_for_redraw (page)) {
			gt_fail ("Page %d was not drawn", i + 1);
			return;
		}
	}
}

static void
gt_cmd_expect_dialog (WBCGtk *wbcg, const char **w)
{
	GtkWidget *dialog;
	gboolean expect_open;

	if (gt_nwords (w) != 1) {
		gt_fail ("ExpectDialog takes yes or no");
		return;
	}
	if (g_ascii_strcasecmp (w[0], "yes") == 0)
		expect_open = TRUE;
	else if (g_ascii_strcasecmp (w[0], "no") == 0)
		expect_open = FALSE;
	else {
		gt_fail ("ExpectDialog takes yes or no");
		return;
	}

	dialog = gt_open_dialog (wbcg);
	if (expect_open) {
		if (dialog == NULL) {
			gt_fail ("No dialog is open");
			return;
		}
	} else {
		if (dialog != NULL) {
			gt_fail ("A dialog is open: \"%s\"",
				 gtk_window_get_title (GTK_WINDOW (dialog)) != NULL
				 ? gtk_window_get_title (GTK_WINDOW (dialog)) : "");
			return;
		}
	}
}

/* The visible window a command can work on: the dialog attached to the
 * workbook or, failing that, the topmost other window that is not a menu
 * or a tooltip.  */
static GtkWidget *
gt_open_window (WBCGtk *wbcg)
{
	GtkWidget *main_window = wbcg != NULL
		? GTK_WIDGET (wbcg_toplevel (wbcg)) : NULL;
	GtkWidget *guru = wbcg != NULL ? wbcg_get_guru (wbcg) : NULL;
	GtkWidget *modal = gt_modal_window (wbcg);
	GList *toplevels, *l;

	if (modal != NULL)
		return modal;
	if (guru != NULL && gtk_widget_get_visible (guru))
		return guru;

	toplevels = gtk_window_list_toplevels ();
	for (l = toplevels; l != NULL; l = l->next) {
		GtkWidget *w = GTK_WIDGET (l->data);
		GdkWindowTypeHint hint;

		if (w == main_window || !gtk_widget_get_visible (w))
			continue;
		hint = gtk_window_get_type_hint (GTK_WINDOW (w));
		if (hint == GDK_WINDOW_TYPE_HINT_TOOLTIP ||
		    hint == GDK_WINDOW_TYPE_HINT_POPUP_MENU ||
		    hint == GDK_WINDOW_TYPE_HINT_DROPDOWN_MENU ||
		    hint == GDK_WINDOW_TYPE_HINT_COMBO)
			continue;
		g_list_free (toplevels);
		return w;
	}
	g_list_free (toplevels);
	return NULL;
}

/* Send the open dialog a delete event, as its window manager close
 * button would.  */
static void
gt_cmd_cancel_dialog (WBCGtk *wbcg, const char **w)
{
	GtkWidget *dialog;
	GdkWindow *window;
	GdkEvent *event;

	if (gt_nwords (w) != 0) {
		gt_fail ("CancelDialog takes no arguments");
		return;
	}
	dialog = gt_open_window (wbcg);
	if (dialog == NULL) {
		gt_fail ("No dialog to cancel");
		return;
	}
	window = gtk_widget_get_window (dialog);
	if (window == NULL) {
		gt_fail ("The dialog has no window");
		return;
	}

	event = gdk_event_new (GDK_DELETE);
	event->any.window = g_object_ref (window);
	event->any.send_event = TRUE;
	gtk_main_do_event (event);
	gdk_event_free (event);
}

/* ExpectFail Start [TEXT] / Verify / Stop: a region in which failures
 * are caught instead of ending the run.  */
static void
gt_cmd_expect_fail (G_GNUC_UNUSED WBCGtk *wbcg, const char **w)
{
	guint n = gt_nwords (w);

	if (n < 1) {
		gt_fail ("ExpectFail takes Start, Verify or Stop");
		return;
	}

	if (g_ascii_strcasecmp (w[0], "Start") == 0) {
		/* Starting again begins a fresh region.  */
		gt.expect_fail = TRUE;
		gt.expect_fail_count = 0;
		gt.expect_fail_matched = 0;
		g_free (gt.expect_fail_text);
		gt.expect_fail_text = n > 1 ? gt_join (w, 1, " ") : NULL;
	} else if (g_ascii_strcasecmp (w[0], "Verify") == 0) {
		if (n != 1) {
			gt_fail ("ExpectFail Verify takes no arguments");
			return;
		}
		if (!gt.expect_fail) {
			gt_fail ("ExpectFail Verify without an ExpectFail Start");
			return;
		}
		if (gt.expect_fail_matched == 0) {
			if (gt.expect_fail_text != NULL)
				gt_fail_fatal ("ExpectFail Verify: no failure containing \"%s\" (saw %u)",
					       gt.expect_fail_text,
					       gt.expect_fail_count);
			gt_fail_fatal ("ExpectFail Verify: no failure happened");
		}
		gt.expect_fail_count = 0;
		gt.expect_fail_matched = 0;
	} else if (g_ascii_strcasecmp (w[0], "Stop") == 0) {
		if (n != 1) {
			gt_fail ("ExpectFail Stop takes no arguments");
			return;
		}
		if (!gt.expect_fail) {
			gt_fail ("ExpectFail Stop without an ExpectFail Start");
			return;
		}
		gt.expect_fail = FALSE;
		gt.expect_fail_count = 0;
		gt.expect_fail_matched = 0;
		g_clear_pointer (&gt.expect_fail_text, g_free);
	} else {
		gt_fail ("ExpectFail takes Start, Verify or Stop");
		return;
	}
}

/* Runs before the widget's class draw handler.  */
static gboolean
cb_draw_started (GtkWidget *widget, cairo_t *cr, gpointer data)
{
	gboolean *drawn = data;

	*drawn = TRUE;
	return FALSE;
}

/* Queue a redraw of WIDGET and wait for the frame containing it to be
 * drawn.  Cell rendering replaces text that does not fit with hash
 * marks, so a comparison must not happen before the drawing.  Returns
 * TRUE if the widget's draw handler ran.  */
static gboolean
wait_for_redraw (GtkWidget *widget)
{
	gboolean drawn = FALSE;
	gulong draw_id;

	if (!gtk_widget_get_realized (widget)) {
		gt_flush_events ();
		return gtk_widget_get_mapped (widget);
	}

	draw_id = g_signal_connect (widget, "draw",
				    G_CALLBACK (cb_draw_started), &drawn);
	gtk_widget_queue_draw (widget);
	gtk_test_widget_wait_for_draw (widget);
	g_signal_handler_disconnect (widget, draw_id);
	return drawn;
}

static void
gt_cmd_expect (WBCGtk *wbcg, const char **w, gboolean entry)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	char *expected;
	GnmCellPos pos;
	GnmCell *cell;
	char *actual;

	if (gt_nwords (w) < 1) {
		gt_fail ("Expect what?");
		return;
	}
	if (!gt_parse_cell (w[0], sheet, &pos)) {
		gt_fail ("Cannot parse cell %s", w[0]);
		return;
	}
	expected = gt_join (w, 1, "");

	cell = sheet_cell_get (sheet, pos.col, pos.row);
	if (!cell)
		actual = g_strdup ("");
	else if (entry)
		actual = gnm_cell_get_entered_text (cell);
	else {
		GtTarget t;
		if (gt_find_in_panes (wbcg_cur_scg (wbcg),
				      pos.col, pos.row, &t))
			wait_for_redraw (t.widget);
		actual = gnm_cell_get_rendered_text (cell);
	}

	if (strcmp (actual, expected) != 0) {
		gt_fail ("%s: expected \"%s\", got \"%s\"", w[0], expected, actual);
		g_free (actual);
		g_free (expected);
		return;
	}

	g_free (actual);
	g_free (expected);
}

static void
gt_cmd_expect_comment (WBCGtk *wbcg, const char **w)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	char *expected;
	GnmCellPos pos;
	GnmComment const *comment;
	char const *actual;
	const char *name;
	gboolean negate = FALSE;

	if (gt_nwords (w) < 1) {
		gt_fail ("ExpectComment what?");
		return;
	}
	name = w[0];
	if (*name == '!') {
		negate = TRUE;
		name++;
	}
	if (!gt_parse_cell (name, sheet, &pos)) {
		gt_fail ("Cannot parse cell %s", name);
		return;
	}

	comment = sheet_get_comment (sheet, &pos);

	if (negate) {
		if (gt_nwords (w) != 1) {
			gt_fail ("ExpectComment ! takes only a cell");
			return;
		}
		if (comment != NULL) {
			gt_fail ("%s has a comment", name);
			return;
		}
		return;
	}

	expected = gt_join (w, 1, "");
	actual = comment ? cell_comment_text_get (comment) : NULL;
	if (actual == NULL)
		actual = "";

	if (strcmp (actual, expected) != 0) {
		gt_fail ("%s: expected comment \"%s\", got \"%s\"",
			 name, expected, actual);
		g_free (expected);
		return;
	}

	g_free (expected);
}

static void
gt_cmd_expect_overflow (WBCGtk *wbcg, const char **w)
{
	Sheet *sheet = wbcg_cur_sheet (wbcg);
	GnmCellPos pos;
	GnmCell *cell;
	GtTarget t;
	GnmRenderedValue *rv;
	const char *name;
	gboolean want_overflow = TRUE;
	gboolean overflow;

	if (gt_nwords (w) != 1) {
		gt_fail ("ExpectOverflow takes a cell");
		return;
	}
	name = w[0];
	if (*name == '!') {
		want_overflow = FALSE;
		name++;
	}
	if (!gt_parse_cell (name, sheet, &pos)) {
		gt_fail ("Cannot parse cell %s", name);
		return;
	}

	cell = sheet_cell_get (sheet, pos.col, pos.row);
	if (!cell) {
		gt_fail ("%s is empty", name);
		return;
	}

	if (gt_find_in_panes (wbcg_cur_scg (wbcg), pos.col, pos.row, &t))
		wait_for_redraw (t.widget);

	rv = gnm_cell_fetch_rendered_value (cell, TRUE);
	overflow = (rv != NULL && rv->numeric_overflow);

	if (overflow && !want_overflow) {
		gt_fail ("%s shows hash marks", name);
		return;
	}
	if (!overflow && want_overflow) {
		gt_fail ("%s does not show hash marks", name);
		return;
	}
}

static void
gt_cmd_expect_visible (WBCGtk *wbcg, const char **w)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	Sheet *sheet;
	GnmCellPos pos;
	GtTarget t;
	const char *name;
	gboolean want_visible = TRUE;
	gboolean visible;

	if (!scg) {
		gt_fail ("No sheet");
		return;
	}
	if (gt_nwords (w) != 1) {
		gt_fail ("ExpectVisible takes a cell");
		return;
	}
	name = w[0];
	if (*name == '!') {
		want_visible = FALSE;
		name++;
	}
	sheet = scg_sheet (scg);
	if (!gt_parse_cell (name, sheet, &pos)) {
		gt_fail ("Cannot parse cell %s", name);
		return;
	}
	if (scg->grid)
		gtk_test_widget_wait_for_draw (GTK_WIDGET (scg->grid));
	gt_target_clear (&t);
	visible = gt_find_in_panes (scg, pos.col, pos.row, &t);

	if (visible && !want_visible) {
		gt_fail ("Cell %s is visible", name);
		return;
	}
	if (!visible && want_visible) {
		gt_fail ("Cell %s is not visible", name);
		return;
	}
}

static void
gt_cmd_expect_selection (WBCGtk *wbcg, const char **w)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);
	char *expected = gt_join (w, 0, "");
	char *actual;

	if (!scg) {
		gt_fail ("No sheet");
		g_free (expected);
		return;
	}
	actual = selection_to_string (scg_view (scg), FALSE);
	if (strcmp (actual, expected) != 0) {
		gt_fail ("Selection: expected \"%s\", got \"%s\"", expected, actual);
		g_free (actual);
		g_free (expected);
		return;
	}
	g_free (actual);
	g_free (expected);
}

static void
gt_cmd_expect_sheet (WBCGtk *wbcg, const char **w)
{
	char *expected = gt_join (w, 0, "");
	const char *actual = wbcg_cur_sheet (wbcg)->name_unquoted;

	if (strcmp (actual, expected) != 0) {
		gt_fail ("Sheet: expected \"%s\", got \"%s\"", expected, actual);
		g_free (expected);
		return;
	}
	g_free (expected);
}

/* The conditions WaitFor knows: return TRUE when the wait is over.  */
typedef gboolean (*GtWaitFunc) (WBCGtk *wbcg);

/* The sheet applies a drag of the split handle 250ms after the handle
 * stopped moving, see cb_resize_pane_motion.  */
static gboolean
gt_wait_pane_drag_handler (WBCGtk *wbcg)
{
	SheetControlGUI *scg = wbcg_cur_scg (wbcg);

	return scg == NULL || scg->pane_drag_handler == 0;
}

/* A dialog that a command can work on, as ExpectDialog sees it.  */
static gboolean
gt_wait_dialog (WBCGtk *wbcg)
{
	return gt_open_dialog (wbcg) != NULL;
}

static gboolean
gt_wait_no_dialog (WBCGtk *wbcg)
{
	return gt_open_dialog (wbcg) == NULL;
}

static const struct {
	const char *name;
	GtWaitFunc done;
} gt_waits[] = {
	{ "pane-drag-handler", gt_wait_pane_drag_handler },
	{ "dialog", gt_wait_dialog },
	{ "no-dialog", gt_wait_no_dialog }
};

static void
gt_cmd_wait_for (WBCGtk *wbcg, const char **w)
{
	guint i;

	if (gt_nwords (w) != 1) {
		gt_fail ("WaitFor takes one condition");
		return;
	}
	for (i = 0; i < G_N_ELEMENTS (gt_waits); i++) {
		if (g_ascii_strcasecmp (w[0], gt_waits[i].name) != 0)
			continue;
		/* Let the main loop run; the timeout of the run puts
		 * an upper limit on this.  */
		while (!gt_waits[i].done (wbcg))
			gtk_main_iteration ();
		return;
	}
	gt_fail ("Unknown WaitFor condition \"%s\"", w[0]);
}

static void
gt_cmd_save (WBCGtk *wbcg, const char **w)
{
	const char *file = w[0];
	const char *id = file ? w[1] : NULL;
	GOFileSaver *fs;
	char *uri;
	WorkbookView *wbv = wb_control_view (GNM_WBC (wbcg));

	if (!file || gt_nwords (w) > 2) {
		gt_fail ("Save takes a file name and optionally a saver id");
		return;
	}
	if (wbcg_is_editing (wbcg)) {
		gt_fail ("Cannot save while editing a cell");
		return;
	}

	fs = id ? go_file_saver_for_id (id) : go_file_saver_for_file_name (file);
	if (!fs)
		fs = go_file_saver_for_id ("Gnumeric_XmlIO:sax");
	if (!fs) {
		gt_fail ("No saver for %s", file);
		return;
	}

	uri = go_filename_to_uri (file);
	if (!workbook_view_save_as (wbv, fs, uri, GO_CMD_CONTEXT (wbcg))) {
		gt_fail ("Saving %s failed", file);
		g_free (uri);
		return;
	}
	workbook_update_history (wb_view_get_workbook (wbv),
				 GNM_FILE_SAVE_AS_STYLE_SAVE);
	g_free (uri);
}

/* ------------------------------------------------------------------------- */

static void
gt_finish (void)
{
	GList *l, *wbs;
	GWeakRef *refs;
	guint i, n, survivors = 0;

	if (gt.expect_fail)
		gt_fail_fatal ("ExpectFail was not stopped");

	if (gt.held.active)
		gt_fail_fatal ("The script ended with mouse button %u held",
			       gt.held.button);

	g_printerr ("gui-test: done\n");
	fflush (stderr);

	/*
	 * Close all windows the way the user would, but without the "save
	 * changes?" question.  The last one to go makes the main loop exit.
	 */
	wbs = g_list_copy (gnm_app_workbook_list ());
	n = g_list_length (wbs);
	refs = g_new0 (GWeakRef, n);
	for (l = wbs, i = 0; l; l = l->next, i++)
		g_weak_ref_init (&refs[i], l->data);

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

	/*
	 * Make sure the workbooks are really gone.  A stray reference would
	 * otherwise keep the workbook (and everything it owns) alive at exit.
	 */
	for (i = 0; i < n; i++) {
		GObject *obj = g_weak_ref_get (&refs[i]);
		if (obj != NULL) {
			survivors++;
			g_object_unref (obj);
		}
	}
	for (i = 0; i < n; i++)
		g_weak_ref_clear (&refs[i]);
	g_free (refs);

	if (survivors > 0)
		gt_fail_fatal ("%u workbook%s survived the end of the script",
			       survivors, survivors == 1 ? "" : "s");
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
			gt_fail_fatal ("Unterminated [ in command");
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
			gt_fail_fatal ("Unexpected text after the options");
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
	gboolean is_keys;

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
	is_keys = g_ascii_strcasecmp (cmd, "Press") == 0 ||
		  g_ascii_strcasecmp (cmd, "Type") == 0;
	toks = gt_tokenize (rest, is_keys);
	w = is_keys ? NULL : gt_words (toks);

	if (opts && opts[0] &&
	    g_ascii_strcasecmp (cmd, "Click") != 0 &&
	    g_ascii_strcasecmp (cmd, "Move") != 0 &&
	    !is_keys)
		gt_fail_fatal ("%s takes no options", cmd);
	if (is_keys && opts && opts[0] &&
	    (g_ascii_strcasecmp (opts[0], "async") != 0 || opts[1]))
		gt_fail_fatal ("Unknown option [%s]", opts[0]);

	if (g_ascii_strcasecmp (cmd, "Click") == 0)
		gt_cmd_click (wbcg, opts, w);
	else if (g_ascii_strcasecmp (cmd, "Action") == 0)
		gt_cmd_action (wbcg, w, FALSE);
	else if (g_ascii_strcasecmp (cmd, "ActionAsync") == 0)
		gt_cmd_action (wbcg, w, TRUE);
	else if (g_ascii_strcasecmp (cmd, "MenuSelect") == 0)
		gt_cmd_menu_select (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "Move") == 0)
		gt_cmd_move (wbcg, opts, w);
	else if (g_ascii_strcasecmp (cmd, "Select") == 0)
		gt_cmd_select (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "SetState") == 0)
		gt_cmd_set_state (wbcg, w);
	else if (is_keys && opts && opts[0]) {
		gt_schedule_press (wbcg, toks);
		toks = g_ptr_array_new_with_free_func (gt_tok_free);
	} else if (is_keys)
		gt_cmd_press (wbcg, toks);
	else if (g_ascii_strcasecmp (cmd, "Pages") == 0)
		gt_cmd_pages (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectDialog") == 0)
		gt_cmd_expect_dialog (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "CancelDialog") == 0)
		gt_cmd_cancel_dialog (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectFail") == 0)
		gt_cmd_expect_fail (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "Expect") == 0)
		gt_cmd_expect (wbcg, w, FALSE);
	else if (g_ascii_strcasecmp (cmd, "ExpectEntry") == 0)
		gt_cmd_expect (wbcg, w, TRUE);
	else if (g_ascii_strcasecmp (cmd, "ExpectComment") == 0)
		gt_cmd_expect_comment (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectVisible") == 0)
		gt_cmd_expect_visible (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectOverflow") == 0)
		gt_cmd_expect_overflow (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectSelection") == 0)
		gt_cmd_expect_selection (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "ExpectSheet") == 0)
		gt_cmd_expect_sheet (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "Save") == 0)
		gt_cmd_save (wbcg, w);
	else if (g_ascii_strcasecmp (cmd, "WaitFor") == 0)
		gt_cmd_wait_for (wbcg, w);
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
		gt_fail_fatal ("Unknown command %s", cmd);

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
	for (i = 0; lines[i]; i++) {
		g_ptr_array_add (gt.lines, lines[i]);
		lines[i] = NULL;
	}
	g_strfreev (lines);
	g_free (contents);

	tmo = g_getenv ("GNM_GUI_TEST_TIMEOUT");
	g_timeout_add_seconds (tmo ? (guint)atoi (tmo) : 60, cb_timeout, NULL);

	gt_schedule (0);
}
