#ifndef GNM_GUI_DEBUG_H_
#define GNM_GUI_DEBUG_H_

#include <gnumeric.h>

G_BEGIN_DECLS

/*
 * Start the GUI test driver if GNM_DEBUG contains "gui-test" and the
 * environment variable GNM_GUI_TEST_SCRIPT names a script ("-" for stdin).
 * Must be called after the first workbook window has been created and
 * before the main loop is entered.  Does nothing otherwise.
 */
void gnm_gui_debug_start (void);

G_END_DECLS

#endif /* GNM_GUI_DEBUG_H_ */
