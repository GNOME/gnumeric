/*
 * dialog-insert-cells.c: Insert a number of cells.
 *
 * Authors:
 *                Miguel de Icaza (miguel@gnu.org)
 * Copyright (C)  Andreas J. Guelzow (aguelzow@taliesin.ca)
 * Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <https://www.gnu.org/licenses/>.
 */
#include <gnumeric-config.h>
#include <glib/gi18n-lib.h>
#include <gnumeric.h>
#include <dialogs/dialogs.h>
#include <dialogs/help.h>

#include <gui-util.h>
#include <selection.h>
#include <workbook.h>
#include <sheet.h>
#include <sheet-view.h>
#include <commands.h>
#include <ranges.h>
#include <cmd-edit.h>
#include <wbc-gtk.h>
#include <command-context.h>
#include <application.h>


#define INSERT_CELL_DIALOG_KEY "insert-cells-dialog"

typedef struct {
	WBCGtk *wbcg;
	GtkWidget          *dialog;
	GtkWidget          *ok_button;
	GtkWidget          *cancel_button;
	GnmRange const     *sel;
	Sheet              *sheet;
	GtkBuilder         *gui;
	gboolean           paste_mode;
} InsertCellState;

static void
cb_insert_cell_destroy (InsertCellState *state)
{
	if (state->gui != NULL)
		g_object_unref (state->gui);
	g_free (state);
}

static void
cb_insert_cell_ok_clicked (G_GNUC_UNUSED GtkWidget *button,
			   InsertCellState *state)
{
	WorkbookControl *wbc = GNM_WBC (state->wbcg);
	SheetView       *sv = wb_control_cur_sheet_view (wbc);
	GtkWidget *radio_0;
	int  cols, rows;
	int i;
	GnmRange sel;
	Sheet *sheet;
	gboolean paste_mode;

	radio_0 = go_gtk_builder_get_widget (state->gui, "radio_0");
	g_return_if_fail (radio_0 != NULL);

	i = gnm_gtk_radio_group_get_selected
	  (gtk_radio_button_get_group (GTK_RADIO_BUTTON (radio_0)));

	sel = *state->sel;
	sheet = state->sheet;
	paste_mode = state->paste_mode;
	cols = range_width (&sel);
	rows = range_height (&sel);

	/*
	 * Close the dialog first so that an error notice does not end up on
	 * top of it.  This frees @state.
	 */
	gtk_widget_destroy (state->dialog);

	if (paste_mode || gnm_app_clipboard_is_cut ()) {
		PasteInsertMode mode;
		switch (i) {
		case 0: mode = PASTE_INSERT_SHIFT_RIGHT; break;
		case 1: mode = PASTE_INSERT_SHIFT_DOWN; break;
		case 2: mode = PASTE_INSERT_ROWS; break;
		default: mode = PASTE_INSERT_COLS; break;
		}
		cmd_paste_insert (wbc, sv, &sel, mode);
	} else {
		switch (i) {
		case 0:
			cmd_shift_rows (wbc, sheet,
					sel.start.col,
					sel.start.row,
					sel.end.row, cols);
			break;
		case 1:
			cmd_shift_cols (wbc, sheet,
					sel.start.col,
					sel.end.col,
					sel.start.row, rows);
			break;
		case 2:
			cmd_insert_rows (wbc, sheet,
					 sel.start.row, rows);
			break;
		default:
			cmd_insert_cols (wbc, sheet,
					 sel.start.col, cols);
			break;
		}
	}
}

static void
cb_insert_cell_cancel_clicked (G_GNUC_UNUSED GtkWidget *button,
			       InsertCellState *state)
{
	gtk_widget_destroy (state->dialog);
	return;
}

static void
dialog_insert_cells_impl (WBCGtk *wbcg, gboolean paste_mode)
{
	GtkBuilder *gui;
	InsertCellState *state;
	WorkbookControl *wbc;
	SheetView       *sv;
	Sheet *sheet;
	GnmRange const *sel;
	int  cols, rows;

	g_return_if_fail (wbcg != NULL);

	wbc = GNM_WBC (wbcg);
	sv = wb_control_cur_sheet_view (wbc);
	sheet = sv_sheet (sv);

	if (!(sel = selection_first_range (sv, GO_CMD_CONTEXT (wbc), _("Insert"))))
		return;
	cols = sel->end.col - sel->start.col + 1;
	rows = sel->end.row - sel->start.row + 1;

	if (range_is_full (sel, sheet, FALSE)) {
		if (paste_mode || gnm_app_clipboard_is_cut ())
			cmd_paste_insert (wbc, sv, sel, PASTE_INSERT_COLS);
		else
			cmd_insert_cols (wbc, sheet, sel->start.col, cols);
		return;
	}
	if (range_is_full (sel, sheet, TRUE)) {
		if (paste_mode || gnm_app_clipboard_is_cut ())
			cmd_paste_insert (wbc, sv, sel, PASTE_INSERT_ROWS);
		else
			cmd_insert_rows (wbc, sheet, sel->start.row, rows);
		return;
	}

	if (gnm_dialog_raise_if_exists (wbcg, INSERT_CELL_DIALOG_KEY))
		return;

	gui = gnm_gtk_builder_load ("res:ui/insert-cells.ui", NULL, GO_CMD_CONTEXT (wbcg));
	if (gui == NULL)
		return;

	state = g_new (InsertCellState, 1);
	state->wbcg  = wbcg;
	state->sel   = sel;
	state->sheet = sv_sheet (sv);
	state->gui   = gui;
	state->paste_mode = paste_mode;
	state->dialog = go_gtk_builder_get_widget (state->gui, "Insert_cells");
	if (state->dialog == NULL) {
		go_gtk_notice_dialog (wbcg_toplevel (wbcg), GTK_MESSAGE_ERROR,
				 _("Could not create the Insert Cell dialog."));
		g_object_unref (state->gui);
		g_free (state);
		return ;
	}

	gnm_dialog_setup_destroy_handlers (GTK_DIALOG (state->dialog),
					   state->wbcg,
					   GNM_DIALOG_DESTROY_CURRENT_SHEET_REMOVED);

	state->ok_button = go_gtk_builder_get_widget (state->gui, "okbutton");
	g_signal_connect (G_OBJECT (state->ok_button),
		"clicked",
		G_CALLBACK (cb_insert_cell_ok_clicked), state);

	state->cancel_button = go_gtk_builder_get_widget (state->gui, "cancelbutton");
	g_signal_connect (G_OBJECT (state->cancel_button),
		"clicked",
		G_CALLBACK (cb_insert_cell_cancel_clicked), state);

	gnm_init_help_button (
		go_gtk_builder_get_widget (state->gui, "helpbutton"),
		GNUMERIC_HELP_LINK_INSERT_CELLS);
	gtk_toggle_button_set_active
		(GTK_TOGGLE_BUTTON (go_gtk_builder_get_widget
				    (state->gui, cols < rows
				     ? "radio_0" : "radio_1")),
		 TRUE);

	wbcg_attach_guru (state->wbcg, state->dialog);
	g_object_set_data_full (G_OBJECT (state->dialog),
		"state", state, (GDestroyNotify) cb_insert_cell_destroy);

	gnm_keyed_dialog (wbcg, GTK_WINDOW (state->dialog),
			       INSERT_CELL_DIALOG_KEY);
	gtk_widget_show (state->dialog);
}

void
dialog_insert_cells (WBCGtk *wbcg)
{
	dialog_insert_cells_impl (wbcg, FALSE);
}

void
dialog_paste_insert (WBCGtk *wbcg)
{
	dialog_insert_cells_impl (wbcg, TRUE);
}
