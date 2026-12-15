/*
 * cmd-edit.c: Various commands to be used by the edit menu.
 *
 * Copyright (C) 2000 Jody Goldberg (jody@gnome.org)
 * Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301
 * USA
 */
#include <gnumeric-config.h>
#include <glib/gi18n-lib.h>
#include <gnumeric.h>
#include <cmd-edit.h>

#include <application.h>
#include <command-context.h>
#include <workbook-control.h>
#include <workbook.h>
#include <sheet.h>
#include <sheet-view.h>
#include <cell.h>
#include <expr.h>
#include <dependent.h>
#include <selection.h>
#include <parse-util.h>
#include <ranges.h>
#include <commands.h>
#include <clipboard.h>
#include <value.h>
#include <wbc-gtk.h>

/**
 * sv_select_cur_row:
 * @sv: The sheet view
 *
 * Selects an entire row
 */
void
sv_select_cur_row (SheetView *sv)
{
	GnmRange const *sel = selection_first_range (sv,  NULL, NULL);
	if (sel != NULL) {
		GnmRange r = *sel;
		sv_selection_reset (sv);
		sv_selection_add_full
			(sv,
			 sv->edit_pos.col, sv->edit_pos.row,
			 0, r.start.row, gnm_sheet_get_last_col (sv->sheet), r.end.row,
			 GNM_SELECTION_MODE_ADD);
		sheet_update (sv->sheet);
	}
}

/**
 * sv_select_cur_col:
 * @sv: The sheet view
 *
 * Selects an entire column
 */
void
sv_select_cur_col (SheetView *sv)
{
	GnmRange const *sel = selection_first_range (sv,  NULL, NULL);
	if (sel != NULL) {
		GnmRange r = *sel;
		sv_selection_reset (sv);
		sv_selection_add_full
			(sv,
			 sv->edit_pos.col, sv->edit_pos.row,
			 r.start.col, 0, r.end.col, gnm_sheet_get_last_row (sv->sheet),
			 GNM_SELECTION_MODE_ADD);
		sheet_update (sv->sheet);
	}
}

/**
 * sv_select_cur_array:
 * @sv: The sheet view
 *
 * If the editpos is part of an array clear the selection and select the array.
 **/
void
sv_select_cur_array (SheetView *sv)
{
	GnmRange a;
	int const c = sv->edit_pos.col;
	int const r = sv->edit_pos.row;

	if (!gnm_cell_array_bound (sheet_cell_get (sv->sheet, c, r), &a))
		return;

	/* leave the edit pos where it is, select the entire array. */
	sv_selection_reset (sv);
	sv_selection_add_full (sv, c, r,
			       a.start.col, a.start.row, a.end.col, a.end.row,
			       GNM_SELECTION_MODE_ADD);
	sheet_update (sv->sheet);
}

static gint
cb_compare_deps (gconstpointer a, gconstpointer b)
{
	GnmCell const *cell_a = *(GnmCell * const *)a;
	GnmCell const *cell_b = *(GnmCell * const *)b;

	// This code assumes all cells are from the same workbook.

	Sheet const *sheet_a = cell_a->base.sheet;
	Sheet const *sheet_b = cell_b->base.sheet;
	if (sheet_a != sheet_b)
		return sheet_a->index_in_wb - sheet_b->index_in_wb;

	int tmp = cell_a->pos.row - cell_b->pos.row;
	if (tmp != 0)
		return tmp;
	return cell_a->pos.col - cell_b->pos.col;
}

/* Remove, in place, everything that is not a cell on @sheet.  */
static void
drop_non_cell_deps (GPtrArray *deps, Sheet const *sheet)
{
	guint i, j = 0;

	for (i = 0; i < deps->len; i++) {
		GnmDependent *dep = g_ptr_array_index (deps, i);
		// We only handle cells on the current sheet.
		if (dependent_is_cell (dep) && dep->sheet == sheet)
			g_ptr_array_index (deps, j++) = dep;
	}
	g_ptr_array_set_size (deps, j);
}


/**
 * sv_select_cur_depends:
 * @sv: The sheet view
 *
 * Select all cells that depend on the expression in the current cell.
 */
void
sv_select_cur_depends (SheetView *sv)
{
	GPtrArray *deps;
	GList *rows = NULL, *ptr = NULL;

	g_return_if_fail (GNM_IS_SHEET_VIEW (sv));

	deps = g_ptr_array_new ();
	gnm_dep_deps_of_cellpos (sv->sheet, sv->edit_pos.col, sv->edit_pos.row, deps);
	drop_non_cell_deps (deps, sv->sheet);
	if (deps->len == 0) {
		g_ptr_array_unref (deps);
		return;
	}

	sv_selection_reset (sv);

	/* Short circuit */
	if (deps->len == 1) {
		GnmCell *cell = g_ptr_array_index (deps, 0);
		sv_selection_add_pos (sv, cell->pos.col, cell->pos.row,
				      GNM_SELECTION_MODE_ADD);
	} else {
		GnmRange *cur = NULL;
		guint i;

		/* Merge the sorted cells into rows */
		g_ptr_array_sort (deps, cb_compare_deps);
		for (i = 0; i < deps->len; i++) {
			GnmCell *cell = g_ptr_array_index (deps, i);

			if (cur == NULL ||
			    cur->end.row != cell->pos.row ||
			    cur->end.col+1 != cell->pos.col) {
				if (cur)
					rows = g_list_prepend (rows, cur);
				cur = g_new (GnmRange, 1);
				cur->start.row = cur->end.row = cell->pos.row;
				cur->start.col = cur->end.col = cell->pos.col;
			} else
				cur->end.col = cell->pos.col;
		}
		if (cur)
			rows = g_list_prepend (rows, cur);

		/* Merge the coalesced rows into ranges */
		while (rows) {
			GnmRange *r1 = rows->data;
			GList *fwd;

			for (fwd = rows->next ; fwd ; ) {
				GnmRange const *r2 = fwd->data;

				if (r1->start.col == r2->start.col &&
				    r1->end.col == r2->end.col &&
				    r1->start.row-1 == r2->end.row) {
					r1->start.row = r2->start.row;
					g_free (fwd->data);
					fwd = g_list_remove (fwd, r2);
				} else
					fwd = fwd->next;
			}

			ptr = g_list_prepend (ptr, r1);
			rows = g_list_remove (rows, r1);
		}

		/* now select the ranges */
		for (GList *p = ptr; p; p = p->next) {
			GnmRange *r = p->data;
			sv_selection_add_range (sv, r);
			g_free (r);
		}
		g_list_free (ptr);
	}
	g_ptr_array_unref (deps);
	sheet_update (sv->sheet);
}

/**
 * sv_select_cur_inputs:
 * @sv: The sheet view
 *
 * Select all cells that are direct potential inputs to the
 * current cell.
 **/
void
sv_select_cur_inputs (SheetView *sv)
{
	GnmCell  *cell;
	GSList   *ranges, *ptr;
	GnmEvalPos ep;

	g_return_if_fail (GNM_IS_SHEET_VIEW (sv));

	cell = sheet_cell_get (sv->sheet,
		sv->edit_pos.col, sv->edit_pos.row);
	if (cell == NULL || !gnm_cell_has_expr (cell))
		return;
	ranges = gnm_expr_top_get_ranges (cell->base.texpr);
	if (ranges == NULL)
		return;

	ep.eval = sv->edit_pos;
	ep.sheet = sv->sheet;
	ep.dep = NULL;

	sv_selection_reset (sv);
	for (ptr = ranges ; ptr != NULL ; ptr = ptr->next) {
		GnmValue *v = ptr->data;
		GnmRangeRef const *r = value_get_rangeref (v);

#warning "FIXME: What do we do in these 3D cases?"
		if ((r->a.sheet == NULL || r->a.sheet == sv->sheet) &&
		    (r->b.sheet == NULL || r->b.sheet == r->a.sheet)) {
		      gint row, col;
		      row = gnm_cellref_get_row (&r->a, &ep);
		      col = gnm_cellref_get_col (&r->a, &ep);
		      sv_selection_add_full
			      (sv, col, row, col, row,
			       gnm_cellref_get_col (&r->b, &ep),
			       gnm_cellref_get_row (&r->b, &ep),
			       GNM_SELECTION_MODE_ADD);
		    }
		value_release (v);
	}
	g_slist_free (ranges);

	sheet_update (sv->sheet);
}

/**
 * cmd_paste:
 * @wbc: workbook control
 * @pt: the paste target
 *
 * Pastes the current cut buffer, copy buffer, or X selection to
 * the destination sheet range.
 *
 * When pasting a cut the destination MUST be the same size as the src.
 *
 * When pasting a copy the destination can be a singleton, or an integer
 * multiple of the size of the source.  This is not tested here.
 * Full undo support.
 **/
void
cmd_paste (WorkbookControl *wbc, GnmPasteTarget const *pt)
{
	GnmCellRegion  *content;
	GnmRange const *src_range;
	GnmRange dst;

	g_return_if_fail (pt != NULL);
	g_return_if_fail (IS_SHEET (pt->sheet));

	dst = pt->range;

	/* Check for locks */
	if (cmd_cell_range_is_locked_effective (pt->sheet, &dst, wbc,
						_("Paste")))
		return ;

	src_range = gnm_app_clipboard_area_get ();
	content = gnm_app_clipboard_contents_get ();

	if (content == NULL && src_range != NULL) {
		/* Pasting a Cut */
		GnmExprRelocateInfo rinfo;
		Sheet *src_sheet = gnm_app_clipboard_sheet_get ();

		/* Validate the size & shape of the target here. */
		int const cols = (src_range->end.col - src_range->start.col);
		int const rows = (src_range->end.row - src_range->start.row);

		if (range_is_singleton (&dst)) {
			dst.end.col = dst.start.col + cols;
			dst.end.row = dst.start.row + rows;
		} else if ((dst.end.col - dst.start.col) != cols ||
			   (dst.end.row - dst.start.row) != rows) {

			char *msg = g_strdup_printf (
				_("destination has a different shape (%dRx%dC) than the original (%dRx%dC)\n\n"
				  "Try selecting a single cell or an area of the same shape and size."),
				(dst.end.row - dst.start.row)+1,
				(dst.end.col - dst.start.col)+1,
				rows+1, cols+1);
			go_cmd_context_error_invalid (GO_CMD_CONTEXT (wbc),
				_("Unable to paste into selection"), msg);
			g_free (msg);
			return;
		}

		/* dst may have been enlarged above; check the real target. */
		if (cmd_cell_range_is_locked_effective (pt->sheet, &dst, wbc,
							_("Paste")))
			return;

		rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
		rinfo.origin = *src_range;
		rinfo.col_offset = dst.start.col - rinfo.origin.start.col;
		rinfo.row_offset = dst.start.row - rinfo.origin.start.row;
		rinfo.origin_sheet = src_sheet;
		rinfo.target_sheet = pt->sheet;

		if (!cmd_paste_cut (wbc, &rinfo, TRUE, NULL))
			gnm_app_clipboard_clear (TRUE);

	/* If this application has marked a selection use it */
	} else if (content != NULL) {
		cmd_paste_copy (wbc, pt, content);
		/* We don't own the contents, so don't unref it.  */
	} else {
		/* See if the control has access to information to paste */
		wb_control_paste_from_selection (wbc, pt);
	}
}

/**
 * cmd_paste_to_selection:
 * @wbc: workbook control
 * @dest_sv: (transfer none): The sheet into which things should be pasted
 * @paste_flags: special paste flags (eg transpose)
 *
 * Using the current selection as a target
 * Full undo support.
 */
void
cmd_paste_to_selection (WorkbookControl *wbc, SheetView *dest_sv, int paste_flags)
{
	GnmRange const *r;
	GnmPasteTarget pt;

	r = selection_first_range (dest_sv, GO_CMD_CONTEXT (wbc), _("Paste"));
	if (!r)
		return;

	pt.sheet = dest_sv->sheet;
	pt.range = *r;
	pt.paste_flags = paste_flags;
	cmd_paste (wbc, &pt);
}

/*
 * The move of the cells in (col,row):(end_col,end_row) by @col_offset and
 * @row_offset, where the far end of the range is the edge of the sheet in the
 * direction of the move.  Returns TRUE, having told the user, if that would
 * push data off the sheet.
 */
static gboolean
shift_get_move (WorkbookControl *wbc, Sheet *sheet,
		GnmRange const *range, int col_offset, int row_offset,
		GnmExprRelocateInfo *rinfo, gboolean *nothing_to_move)
{
	rinfo->reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
	rinfo->col_offset = col_offset;
	rinfo->row_offset = row_offset;
	rinfo->origin_sheet = rinfo->target_sheet = sheet;
	rinfo->origin = *range;
	*nothing_to_move = FALSE;

	if (col_offset > 0 || row_offset > 0) {
		GnmRange r = rinfo->origin;
		if (col_offset > 0)
			r.start.col = r.end.col - col_offset + 1;
		else
			r.start.row = r.end.row - row_offset + 1;

		if (!sheet_is_region_empty (sheet, &r)) {
			go_gtk_notice_dialog (wbcg_toplevel (WBC_GTK (wbc)), GTK_MESSAGE_ERROR,
					      _("Inserting these cells would push data off the sheet. "
						"Please enlarge the sheet first."));
			return TRUE;
		}
		rinfo->origin.end.col -= col_offset;
		rinfo->origin.end.row -= row_offset;
		/* The region is empty and reaches the edge: nothing to move. */
		if (rinfo->origin.end.col < rinfo->origin.start.col ||
		    rinfo->origin.end.row < rinfo->origin.start.row)
			*nothing_to_move = TRUE;
	}

	return FALSE;
}

/**
 * cmd_shift_get_move:
 * @wbc: The error context.
 * @sheet: the sheet
 * @target: the cells to make room for
 * @down: whether to shift cells down rather than right
 * @rinfo: (out): the move
 * @nothing_to_move: (out): set when no move is needed
 *
 * Returns: %TRUE if there was a problem.
 **/
gboolean
cmd_shift_get_move (WorkbookControl *wbc, Sheet *sheet,
		    GnmRange const *target, gboolean down,
		    GnmExprRelocateInfo *rinfo, gboolean *nothing_to_move)
{
	GnmRange r = *target;

	if (down)
		r.end.row = gnm_sheet_get_last_row (sheet);
	else
		r.end.col = gnm_sheet_get_last_col (sheet);

	return shift_get_move (wbc, sheet, &r,
			       down ? 0 : range_width (target),
			       down ? range_height (target) : 0,
			       rinfo, nothing_to_move);
}

/**
 * cmd_shift_rows:
 * @wbc: The error context.
 * @sheet: the sheet
 * @col: column marking the start of the shift
 * @start_row: first row
 * @end_row: end row
 * @count: numbers of columns to shift.  negative numbers will
 *		delete count columns, positive number will insert
 *		count columns.
 *
 * Takes the cells in the region (col,start_row):(MAX_COL,end_row)
 * and copies them @count units (possibly negative) to the right.
 **/
void
cmd_shift_rows (WorkbookControl *wbc, Sheet *sheet,
		int col, int start_row, int end_row, int count)
{
	GnmExprRelocateInfo rinfo;
	gboolean nothing_to_move;
	GnmRange r;
	char *desc;

	range_init (&r, col, start_row,
		    gnm_sheet_get_last_col (sheet), end_row);
	if (shift_get_move (wbc, sheet, &r, count, 0, &rinfo, &nothing_to_move) ||
	    nothing_to_move)
		return;

	desc = g_strdup_printf ((start_row != end_row)
				? _("Shift rows %s")
				: _("Shift row %s"),
				rows_name (start_row, end_row));
	cmd_paste_cut (wbc, &rinfo, FALSE, desc);
}

/**
 * cmd_shift_cols:
 * @wbc:	The error context.
 * @sheet:	the sheet
 * @start_col:	first column
 * @end_col:	end column
 * @row:	row marking the start of the shift
 * @count:	numbers of rows to shift.  a negative numbers will
 *		delete count rows, positive number will insert
 *		count rows.
 *
 * Takes the cells in the region (start_col,row):(end_col,MAX_ROW)
 * and copies them @count units (possibly negative) downwards.
 */
void
cmd_shift_cols (WorkbookControl *wbc, Sheet *sheet,
		int start_col, int end_col, int row, int count)
{
	GnmExprRelocateInfo rinfo;
	gboolean nothing_to_move;
	GnmRange r;
	char *desc;

	range_init (&r, start_col, row,
		    end_col, gnm_sheet_get_last_row (sheet));
	if (shift_get_move (wbc, sheet, &r, 0, count, &rinfo, &nothing_to_move) ||
	    nothing_to_move)
		return;

	desc = g_strdup_printf ((start_col != end_col)
				? _("Shift columns %s")
				: _("Shift column %s"),
				cols_name (start_col, end_col));
	cmd_paste_cut (wbc, &rinfo, FALSE, desc);
}

/**
 * cmd_paste_insert:
 * @wbc: workbook control
 * @dest_sv: target sheet view
 * @target_range: (nullable): target range; if %NULL, the first range of the
 * current selection is used
 * @mode: how to make room for the new cells
 *
 * Makes room at the target and moves the cut cells, or pastes the copied
 * cells, there.  This is a single undo item.  Nothing is changed if any part
 * of it cannot be done.  Without anything on the clipboard it just inserts.
 **/
void
cmd_paste_insert (WorkbookControl *wbc, SheetView *dest_sv,
		  GnmRange const *target_range, PasteInsertMode mode)
{
	GnmRange const *dst_range;
	GnmRange const *src_range;
	GnmCellRegion *content;
	Sheet *dest_sheet;
	Sheet *src_sheet;
	gboolean is_cut;
	int cols, rows;
	GnmRange orig_src, moved_src;
	GnmRange target_area;

	g_return_if_fail (GNM_IS_SHEET_VIEW (dest_sv));

	dest_sheet = dest_sv->sheet;
	if (target_range != NULL)
		dst_range = target_range;
	else
		dst_range = selection_first_range (dest_sv, GO_CMD_CONTEXT (wbc), _("Insert Cells"));
	if (!dst_range)
		return;

	src_range = gnm_app_clipboard_area_get ();
	content = gnm_app_clipboard_contents_get ();
	src_sheet = gnm_app_clipboard_sheet_get ();

	if (content != NULL) {
		/* Copied cells */
		is_cut = FALSE;
		cols = content->cols;
		rows = content->rows;
	} else if (src_range != NULL) {
		/* Cut cells */
		is_cut = TRUE;
		cols = range_width (src_range);
		rows = range_height (src_range);
	} else {
		/* Plain insert without clipboard */
		cols = range_width (dst_range);
		rows = range_height (dst_range);
		switch (mode) {
		case PASTE_INSERT_SHIFT_RIGHT:
			cmd_shift_rows (wbc, dest_sheet, dst_range->start.col, dst_range->start.row, dst_range->end.row, cols);
			break;
		case PASTE_INSERT_SHIFT_DOWN:
			cmd_shift_cols (wbc, dest_sheet, dst_range->start.col, dst_range->end.col, dst_range->start.row, rows);
			break;
		case PASTE_INSERT_ROWS:
			cmd_insert_rows (wbc, dest_sheet, dst_range->start.row, rows);
			break;
		case PASTE_INSERT_COLS:
			cmd_insert_cols (wbc, dest_sheet, dst_range->start.col, cols);
			break;
		}
		return;
	}

	/* A copy of just objects has no cells to make room for.  */
	if (cols < 1 || rows < 1)
		return;

	target_area.start = dst_range->start;
	target_area.end.col = target_area.start.col + cols - 1;
	target_area.end.row = target_area.start.row + rows - 1;

	if (is_cut) {
		orig_src = moved_src = *src_range;
	}

	if (is_cut && src_sheet == dest_sheet) {
		/* The part of the sheet that moves to make room.  */
		GnmRange shifted = target_area;

		if (range_overlap (&orig_src, &target_area)) {
			go_gtk_notice_dialog (wbcg_toplevel (WBC_GTK (wbc)), GTK_MESSAGE_ERROR,
					      _("Cannot insert cut cells into the source selection."));
			return;
		}

		if (mode == PASTE_INSERT_ROWS) {
			shifted.start.col = 0;
			shifted.end.col = gnm_sheet_get_last_col (dest_sheet);
		}
		if (mode == PASTE_INSERT_COLS) {
			shifted.start.row = 0;
			shifted.end.row = gnm_sheet_get_last_row (dest_sheet);
		}
		if (mode == PASTE_INSERT_ROWS || mode == PASTE_INSERT_SHIFT_DOWN)
			shifted.end.row = gnm_sheet_get_last_row (dest_sheet);
		else
			shifted.end.col = gnm_sheet_get_last_col (dest_sheet);

		if (range_overlap (&orig_src, &shifted)) {
			if (!range_contained (&orig_src, &shifted)) {
				go_gtk_notice_dialog (wbcg_toplevel (WBC_GTK (wbc)), GTK_MESSAGE_ERROR,
						      _("Inserting here would split the cut cells."));
				return;
			}

			/* The source moves along with everything else.  */
			if (mode == PASTE_INSERT_ROWS || mode == PASTE_INSERT_SHIFT_DOWN) {
				moved_src.start.row += rows;
				moved_src.end.row += rows;
			} else {
				moved_src.start.col += cols;
				moved_src.end.col += cols;
			}
		}
	}

	if (is_cut) {
		GnmExprRelocateInfo rinfo;

		rinfo.reloc_type = GNM_EXPR_RELOCATE_MOVE_RANGE;
		rinfo.origin = moved_src;
		rinfo.col_offset = target_area.start.col - moved_src.start.col;
		rinfo.row_offset = target_area.start.row - moved_src.start.row;
		rinfo.origin_sheet = src_sheet;
		rinfo.target_sheet = dest_sheet;
		if (!cmd_insert_cells (wbc, dest_sheet, mode, &target_area,
				       &rinfo, NULL))
			gnm_app_clipboard_clear (TRUE);
	} else
		cmd_insert_cells (wbc, dest_sheet, mode, &target_area,
				  NULL, content);
}
