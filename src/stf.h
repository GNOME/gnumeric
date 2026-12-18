#ifndef GNM_STF_H_
#define GNM_STF_H_

#include <gnumeric.h>

G_BEGIN_DECLS

void gnm_stf_init_ (void);
void gnm_stf_shutdown_ (void);
void stf_text_to_columns (WorkbookControl *wbc, GOCmdContext *cc);

G_END_DECLS

#endif /* GNM_STF_H_ */
