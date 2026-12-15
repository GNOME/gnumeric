#ifndef GNM_WORKBOOK_CONTROL_PRIV_H_
#define GNM_WORKBOOK_CONTROL_PRIV_H_

#include <workbook-control.h>
#include <goffice/goffice.h>

G_BEGIN_DECLS

struct WorkbookControl_ {
	GODocControl base;

	WorkbookView *wb_view;

	gulong clipboard_changed_signal;
};
typedef struct {
	GODocControlClass base;

	/*
	 * Create a new control of the same kind as @wbc and attach it to a
	 * view.  @wbc is borrowed and is only used for class and context.
	 *
	 * If @wbv is non-NULL, the new control is attached to that existing
	 * view and @wb is ignored.  Otherwise a new view is created for @wb
	 * (or for a fresh workbook when @wb is NULL).  @wbv and @wb are
	 * borrowed; the implementation must not consume the caller's
	 * reference.  @extra is class-specific, for example a #GdkScreen.
	 *
	 * The result is owned by the view it is attached to.
	 */
	WorkbookControl *(*control_new) (WorkbookControl *wbc, WorkbookView *wbv, Workbook *wb,
					 void *extra);
	void (*init_state) (WorkbookControl *wbc);

	/* Actions on the workbook UI */
	void (*style_feedback)	    (WorkbookControl *wbc, GnmStyle const *changes);
	void (*edit_line_set)	    (WorkbookControl *wbc, char const *text);
	void (*edit_finish)	    (WorkbookControl *wbc, gboolean accept);
	void (*selection_descr_set) (WorkbookControl *wbc, char const *text);
	void (*update_action_sensitivity)  (WorkbookControl *wbc);
	struct WbcSheetManager_ {
		void (*add)	(WorkbookControl *wbc, SheetView *sv);
		void (*remove)	(WorkbookControl *wbc, Sheet *sheet);
		void (*focus)   (WorkbookControl *wbc, Sheet *sheet);
		void (*remove_all) (WorkbookControl *wbc);
	} sheet;
	struct WbcUndoRedo_ {
		void (*truncate)(WorkbookControl *wbc, int n, gboolean is_undo);
		void (*pop)	(WorkbookControl *wbc, gboolean is_undo);
		void (*push)	(WorkbookControl *wbc, gboolean is_undo,
				 char const *text, gpointer key);
		void (*labels)	(WorkbookControl *wbc,
				 char const *undo, char const *redo);
	} undo_redo;
	struct WbcMenuState_ {
		void (*update)      (WorkbookControl *wbc, int flags);
	} menu_state;

	gboolean (*claim_selection)      (WorkbookControl *wbc);
	void	 (*paste_from_selection) (WorkbookControl *wbc,
					  GnmPasteTarget const *pt);
	int	  (*validation_msg)	 (WorkbookControl *wbc, ValidationStyle v,
					  char const *title, char const *msg);
} WorkbookControlClass;

#define GNM_WBC_CLASS(k) (G_TYPE_CHECK_CLASS_CAST ((k), GNM_WBC_TYPE, WorkbookControlClass))

G_END_DECLS

#endif /* GNM_WORKBOOK_CONTROL_PRIV_H_ */
