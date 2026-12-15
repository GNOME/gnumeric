/*
 * dao-gui-utils.c:
 *
 * Authors:
 *   Jukka-Pekka Iivonen <jiivonen@hutcs.cs.hut.fi>
 *   Andreas J. Guelzow  <aguelzow@taliesin.ca>
 *
 * (C) Copyright 2000, 2001 by Jukka-Pekka Iivonen <jiivonen@hutcs.cs.hut.fi>
 * (C) Copyright 2001, 2002 by Andreas J. Guelzow  <aguelzow@taliesin.ca>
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
#include <dialogs/dao-gui-utils.h>

#include <value.h>
#include <gui-util.h>
#include <selection.h>
#include <widgets/gnm-dao.h>
#include <dialogs/tool-dialogs.h>


/**
 * dialog_tool_preset_to_range:
 * @state: the #GnmGenericToolState for the tool dialog
 *
 * Load selection into range and switch to output range
 *
 **/

void
dialog_tool_preset_to_range (GnmGenericToolState *state)
{
	GnmRange const *sel;
	GtkWidget *w;

	g_return_if_fail (state != NULL);
	g_return_if_fail (state->gdao != NULL);

	sel = selection_first_range (state->sv, NULL, NULL);
	if (sel == NULL)
		return;
	gnm_dao_load_range (GNM_DAO (state->gdao), sel);
	gnm_dao_focus_output_range (GNM_DAO (state->gdao));

	w = go_gtk_builder_get_widget (state->gui, "notebook1");
	g_return_if_fail (w && GTK_IS_NOTEBOOK (w));
	gtk_notebook_set_current_page (GTK_NOTEBOOK(w), 0);
}


/**
 * dialog_tool_init_outputs: (skip)
 * @state: #GnmGenericToolState
 * @sensitivity_cb: callback for the output widget's readiness-changed signal
 *
 * Setup the standard output information
 *
 **/
void
dialog_tool_init_outputs (GnmGenericToolState *state, GCallback sensitivity_cb)
{
	GtkWidget *dao_box;

	g_return_if_fail (state != NULL);

	dao_box = go_gtk_builder_get_widget (state->gui, "dao");

	if (dao_box == NULL) {
		state->gdao = NULL;
		return;
	}

	state->gdao = gnm_dao_new (state->wbcg, NULL);
	if (state->gdao == NULL)
		return;
	gtk_box_pack_start (GTK_BOX (dao_box), state->gdao,
			    TRUE, TRUE, 0);
	gtk_widget_show (state->gdao);
	g_signal_connect_after (G_OBJECT (state->gdao),
				"readiness-changed",
				G_CALLBACK (sensitivity_cb), state);
	gnm_editable_enters (GTK_WINDOW (state->dialog),
				  GTK_WIDGET (state->gdao));
}

/**
 * dao_parse_output: (skip)
 * @state: (nullable): #GnmGenericToolState
 *
 * Create a dao filled with information from the standard output section
 * of a dialog
 *
 * Returns: (transfer full) (nullable): the parsed #data_analysis_output_t,
 * or %NULL if the output specification is invalid.
 **/
data_analysis_output_t *
dao_parse_output (GnmGenericToolState *state)
{
	data_analysis_output_t *this_dao;

	if (state == NULL || state->gdao == NULL)
		return NULL;

	this_dao = gnm_dao_create_dao (GNM_DAO (state->gdao));
	if (this_dao == NULL)
		return NULL;

	if (this_dao->type == GNM_DAO_OUTPUT_INPLACE) {
		GnmValue *output_range
			= gnm_expr_entry_parse_as_value (
				state->input_entry, state->sheet);

		if (output_range == NULL ||
		    !VALUE_IS_CELLRANGE (output_range)) {
			value_release (output_range);
			dao_free (this_dao);
			return NULL;
		}

		dao_load_from_value (this_dao, output_range);
		value_release (output_range);
	}

	return this_dao;
}
