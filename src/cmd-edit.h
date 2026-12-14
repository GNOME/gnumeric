#ifndef GNM_CMD_EDIT_H_
#define GNM_CMD_EDIT_H_

#include <gnumeric.h>

G_BEGIN_DECLS

/* TODO : move these to selection */
void sv_select_cur_row	   (SheetView *sv);
void sv_select_cur_col	   (SheetView *sv);
void sv_select_cur_array   (SheetView *sv);
void sv_select_cur_depends (SheetView *sv);
void sv_select_cur_inputs  (SheetView *sv);

void cmd_paste_to_selection (WorkbookControl *wbc, SheetView *dest_sv, int paste_flags);
void cmd_paste		    (WorkbookControl *wbc, GnmPasteTarget const *pt);

void cmd_shift_cols  (WorkbookControl *wbc, Sheet *sheet,
		      int start_col, int end_col,
		      int row,       int count);
void cmd_shift_rows  (WorkbookControl *wbc, Sheet *sheet,
		      int col,
		      int start_row, int end_row, int count);

typedef enum {
	PASTE_INSERT_SHIFT_RIGHT = 0,
	PASTE_INSERT_SHIFT_DOWN = 1,
	PASTE_INSERT_ROWS = 2,
	PASTE_INSERT_COLS = 3
} PasteInsertMode;

/* The move that makes room for @target by shifting cells down or right */
gboolean cmd_shift_get_move (WorkbookControl *wbc, Sheet *sheet,
			     GnmRange const *target, gboolean down,
			     GnmExprRelocateInfo *rinfo,
			     gboolean *nothing_to_move);

void cmd_paste_insert (WorkbookControl *wbc, SheetView *dest_sv, GnmRange const *target_range, PasteInsertMode mode);

G_END_DECLS

#endif /* GNM_CMD_EDIT_H_ */
