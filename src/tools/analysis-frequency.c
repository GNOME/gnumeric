/*
 * analysis-frequency.c:
 *
 * Author:
 *   Andreas J. Guelzow  <aguelzow@pyrshep.ca>
 *
 * (C) Copyright 2008 by Andreas J. Guelzow  <aguelzow@pyrshep.ca>
 * Copyright (C) 2026 Morten Welinder (terra@gnome.org)
 *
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
#include <tools/analysis-frequency.h>
#include <tools/analysis-tools.h>
#include <value.h>
#include <position.h>
#include <ranges.h>
#include <expr.h>
#include <func.h>
#include <numbers.h>
#include <sheet-object-graph.h>
#include <goffice/goffice.h>
#include <sheet.h>

GType
gnm_freq_tool_chart_get_type (void)
{
	static GType etype = 0;
	if (etype == 0) {
		static GEnumValue const values[] = {
			{ GNM_FREQ_TOOL_NO_CHART,
			  "GNM_FREQ_TOOL_NO_CHART",
			  "none"
			},
			{ GNM_FREQ_TOOL_BAR_CHART,
			  "GNM_FREQ_TOOL_BAR_CHART",
			  "bar"
			},
			{ GNM_FREQ_TOOL_COLUMN_CHART,
			  "GNM_FREQ_TOOL_COLUMN_CHART",
			  "column"
			},
			{ 0, NULL, NULL }
		};
		etype = g_enum_register_static ("gnm_freq_tool_chart_t", values);
	}
	return etype;
}

G_DEFINE_TYPE (GnmFrequencyTool, gnm_frequency_tool, GNM_TYPE_GENERIC_ANALYSIS_TOOL)

enum {
	FREQUENCY_PROP_0,
	FREQUENCY_PROP_PREDETERMINED,
	FREQUENCY_PROP_MAX,
	FREQUENCY_PROP_MIN,
	FREQUENCY_PROP_N,
	FREQUENCY_PROP_PERCENTAGE,
	FREQUENCY_PROP_EXACT,
	FREQUENCY_PROP_CHART
};

static void
gnm_frequency_tool_set_property (GObject *object, guint property_id,
				 GValue const *value, GParamSpec *pspec)
{
	GnmFrequencyTool *tool = GNM_FREQUENCY_TOOL (object);

	switch (property_id) {
	case FREQUENCY_PROP_PREDETERMINED:
		tool->predetermined = g_value_get_boolean (value);
		break;
	case FREQUENCY_PROP_MAX:
		tool->max = g_value_get_double (value);
		break;
	case FREQUENCY_PROP_MIN:
		tool->min = g_value_get_double (value);
		break;
	case FREQUENCY_PROP_N:
		tool->n = g_value_get_int (value);
		break;
	case FREQUENCY_PROP_PERCENTAGE:
		tool->percentage = g_value_get_boolean (value);
		break;
	case FREQUENCY_PROP_EXACT:
		tool->exact = g_value_get_boolean (value);
		break;
	case FREQUENCY_PROP_CHART:
		tool->chart = g_value_get_enum (value);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
		break;
	}
}

static void
gnm_frequency_tool_get_property (GObject *object, guint property_id,
				 GValue *value, GParamSpec *pspec)
{
	GnmFrequencyTool *tool = GNM_FREQUENCY_TOOL (object);

	switch (property_id) {
	case FREQUENCY_PROP_PREDETERMINED:
		g_value_set_boolean (value, tool->predetermined);
		break;
	case FREQUENCY_PROP_MAX:
		g_value_set_double (value, tool->max);
		break;
	case FREQUENCY_PROP_MIN:
		g_value_set_double (value, tool->min);
		break;
	case FREQUENCY_PROP_N:
		g_value_set_int (value, tool->n);
		break;
	case FREQUENCY_PROP_PERCENTAGE:
		g_value_set_boolean (value, tool->percentage);
		break;
	case FREQUENCY_PROP_EXACT:
		g_value_set_boolean (value, tool->exact);
		break;
	case FREQUENCY_PROP_CHART:
		g_value_set_enum (value, tool->chart);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
		break;
	}
}

static void
gnm_frequency_tool_init (GnmFrequencyTool *tool)
{
	tool->predetermined = FALSE;
	tool->max = 0.0;
	tool->min = 0.0;
	tool->n = 1;
	tool->percentage = FALSE;
	tool->exact = FALSE;
	tool->chart = GNM_FREQ_TOOL_NO_CHART;
	tool->bin = NULL;
	tool->categories = NULL;
}

static void
gnm_frequency_tool_finalize (GObject *obj)
{
	GnmFrequencyTool *tool = GNM_FREQUENCY_TOOL (obj);
	value_release (tool->bin);
	g_clear_pointer (&tool->categories, g_ptr_array_unref);
	G_OBJECT_CLASS (gnm_frequency_tool_parent_class)->finalize (obj);
}

/*
 * Automatic categories: the distinct values found in the input.  Values
 * that are equal according to the comparison used for counting (see
 * "exact") are the same category.  If there are more than ftool->n
 * of them, the rarest are dropped (ties are resolved in favor of the
 * smaller values).  The categories that remain are in ascending order.
 */

typedef struct {
	GnmValue const *v;
	guint count;
	guint pos;
} FrequencyRun;

static int
frequency_run_cmp_count (gconstpointer pa, gconstpointer pb)
{
	FrequencyRun const *a = pa;
	FrequencyRun const *b = pb;

	if (a->count != b->count)
		return a->count > b->count ? -1 : 1;
	return (a->pos > b->pos) - (a->pos < b->pos);
}

static int
frequency_run_cmp_pos (gconstpointer pa, gconstpointer pb)
{
	FrequencyRun const *a = pa;
	FrequencyRun const *b = pb;

	return (a->pos > b->pos) - (a->pos < b->pos);
}

static int
frequency_value_cmp (GnmValue const *a, GnmValue const *b, gboolean exact)
{
	switch (value_compare (a, b, exact)) {
	case IS_EQUAL:   return 0;
	case IS_LESS:    return -1;
	case IS_GREATER: return 1;
	default:         return (int)a->v_any.type - (int)b->v_any.type;
	}
}

static int
frequency_value_cmp_data (gconstpointer pa, gconstpointer pb, gpointer user)
{
	return frequency_value_cmp (*(GnmValue const **)pa,
				    *(GnmValue const **)pb,
				    GPOINTER_TO_INT (user));
}

static GnmValue *
cb_frequency_collect (GnmValueIter const *iter, gpointer user)
{
	GPtrArray *vals = user;
	GnmValue const *v = iter->v;

	if (!VALUE_IS_EMPTY (v) && !VALUE_IS_ERROR (v))
		g_ptr_array_add (vals, value_dup (v));
	return NULL;
}

static void
gnm_frequency_tool_collect_categories (GnmFrequencyTool *ftool,
				       data_analysis_output_t *dao)
{
	GnmGenericAnalysisTool *gtool = &ftool->parent;
	GPtrArray *vals = g_ptr_array_new_with_free_func
		((GDestroyNotify)value_release);
	GArray *runs;
	GSList *l;
	guint ui;

	g_clear_pointer (&ftool->categories, g_ptr_array_unref);
	ftool->categories = g_ptr_array_new_with_free_func
		((GDestroyNotify)value_release);

	for (l = gtool->base.input; l; l = l->next) {
		GnmValue const *val_in = l->data;
		GnmValue *val = value_dup (val_in);
		GnmEvalPos ep;
		Sheet *sheet;

		if (!VALUE_IS_CELLRANGE (val)) {
			value_release (val);
			continue;
		}

		// Skip the labels, like perform_calc does.
		if (gtool->base.labels) {
			switch (gtool->base.group_by) {
			case GNM_TOOL_GROUPED_BY_ROW:
				val->v_range.cell.a.col++;
				break;
			default:
				val->v_range.cell.a.row++;
				break;
			}
		}

		if (val->v_range.cell.a.col <= val->v_range.cell.b.col &&
		    val->v_range.cell.a.row <= val->v_range.cell.b.row) {
			sheet = val->v_range.cell.a.sheet;
			if (!sheet)
				sheet = dao->ref_sheet;
			eval_pos_init_sheet (&ep, sheet);
			value_area_foreach (val, &ep, CELL_ITER_IGNORE_BLANK,
					    cb_frequency_collect, vals);
		}
		value_release (val);
	}

	g_ptr_array_sort_with_data (vals, frequency_value_cmp_data,
				    GINT_TO_POINTER (ftool->exact));

	// Collapse the sorted values into runs of equal values.
	runs = g_array_new (FALSE, FALSE, sizeof (FrequencyRun));
	for (ui = 0; ui < vals->len; ui++) {
		GnmValue const *v = g_ptr_array_index (vals, ui);
		FrequencyRun *last = runs->len > 0
			? &g_array_index (runs, FrequencyRun, runs->len - 1)
			: NULL;

		if (last && frequency_value_cmp (last->v, v, ftool->exact) == 0) {
			last->count++;
		} else {
			FrequencyRun run;
			run.v = v;
			run.count = 1;
			run.pos = runs->len;
			g_array_append_val (runs, run);
		}
	}

	// Too many?  Keep the most frequent ones, but retain value order.
	if (runs->len > (guint)ftool->n) {
		g_array_sort (runs, frequency_run_cmp_count);
		g_array_set_size (runs, ftool->n);
		g_array_sort (runs, frequency_run_cmp_pos);
	}

	for (ui = 0; ui < runs->len; ui++) {
		FrequencyRun const *run = &g_array_index (runs, FrequencyRun, ui);
		g_ptr_array_add (ftool->categories, value_dup (run->v));
	}
	g_array_free (runs, TRUE);

	g_ptr_array_unref (vals);
}

static gboolean
gnm_frequency_tool_update_dao (GnmAnalysisTool *tool, data_analysis_output_t *dao)
{
	GnmFrequencyTool *ftool = GNM_FREQUENCY_TOOL (tool);
	GnmGenericAnalysisTool *gtool = &ftool->parent;
	int i, j;

	analysis_tool_prepare_input_range (gtool);
	if (!analysis_tool_check_input_homogeneity (gtool)) {
		gtool->base.err = gtool->base.group_by + 1;
		return TRUE;
	}

	i = g_slist_length (gtool->base.input);
	if (ftool->predetermined) {
		GnmRange range;
		range_init_value (&range, ftool->bin);
		j = range_height (&range) * range_width (&range);
	} else {
		gnm_frequency_tool_collect_categories (ftool, dao);
		j = ftool->categories->len;
	}

	dao_adjust (dao, 1 + i, 1 + j);
	return FALSE;
}

static char *
gnm_frequency_tool_update_descriptor (G_GNUC_UNUSED GnmAnalysisTool *tool, data_analysis_output_t *dao)
{
	return dao_command_descriptor (dao, _("Frequency Table (%s)"));
}

static gboolean
gnm_frequency_tool_prepare_output_range (G_GNUC_UNUSED GnmAnalysisTool *tool, WorkbookControl *wbc, data_analysis_output_t *dao)
{
	dao_prepare_output (wbc, dao, _("Frequency Table"));
	return FALSE;
}

static gboolean
gnm_frequency_tool_format_output_range (G_GNUC_UNUSED GnmAnalysisTool *tool, WorkbookControl *wbc, data_analysis_output_t *dao)
{
	return dao_format_output (wbc, dao, _("Frequency Table"));
}

static gboolean
gnm_frequency_tool_perform_calc (GnmAnalysisTool *tool, WorkbookControl *wbc, data_analysis_output_t *dao)
{
	GnmFrequencyTool *ftool = GNM_FREQUENCY_TOOL (tool);
	GnmGenericAnalysisTool *gtool = &ftool->parent;
	gint i_limit, col;
	GSList *l;
	GnmFunc *fd_rows = NULL;
	GnmFunc *fd_columns = NULL;
	GnmFunc *fd_exact = NULL;
	GnmFunc *fd_sum = gnm_func_get_and_use ("SUM");
	GnmFunc *fd_if = gnm_func_get_and_use ("IF");
	GnmFunc *fd_index = gnm_func_get_and_use ("INDEX");
	GnmFunc *fd_isblank = gnm_func_get_and_use ("ISBLANK");

	if (ftool->exact) {
		fd_exact = gnm_func_get_and_use ("EXACT");
	}
	if (ftool->percentage) {
		fd_rows = gnm_func_get_and_use ("ROWS");
		fd_columns = gnm_func_get_and_use ("COLUMNS");
	}
	/* General Info */

	dao_set_italic (dao, 0, 0, 0, 1);
	set_cell_text_col (dao, 0, 0, _("/Frequency Table"
					"/Category"));

	/* Setting up the categories */

	if (ftool->predetermined) {
		int row = 2, i, j, i_h_limit, i_w_limit;
		GnmExpr const *expr_bin;
		GnmRange range;

		range_init_value (&range, ftool->bin);
		i_h_limit = range_height (&range);
		i_w_limit = range_width (&range);
		i_limit = i_h_limit * i_w_limit;

		expr_bin = gnm_expr_new_constant (ftool->bin);

		for (i = 1; i <= i_h_limit; i++)
			for (j = 1; j <= i_w_limit; j++) {
				GnmExpr const *expr_index;

				expr_index =  gnm_expr_new_funcall3
					(fd_index,
					 gnm_expr_copy (expr_bin),
					 gnm_expr_new_constant (value_new_int (i)),
					 gnm_expr_new_constant (value_new_int (j)));

				dao_set_cell_expr (dao, 0, row++,
						   gnm_expr_new_funcall3
						   (fd_if,
						    gnm_expr_new_funcall1
						    (fd_isblank,
						     gnm_expr_copy (expr_index)),
						    gnm_expr_new_constant (value_new_string ("")),
						    expr_index));
			}
		gnm_expr_free (expr_bin);
	} else {
		guint ui;

		// Normally set up by update_dao.
		if (!ftool->categories)
			gnm_frequency_tool_collect_categories (ftool, dao);

		i_limit = ftool->categories->len;
		for (ui = 0; ui < ftool->categories->len; ui++)
			dao_set_cell_value (dao, 0, 2 + ui,
					    value_dup (g_ptr_array_index (ftool->categories, ui)));
	}

	for (l = gtool->base.input, col = 1; l; col++, l = l->next) {
		GnmValue const *val_in = l->data;
		GnmValue *val = value_dup (val_in);
		GnmValue *val_c = NULL;
		GnmExpr const *expr_count;
		GnmExpr const *expr_data;
		GnmExpr const *expr_if;
		int i, row = 2;


		dao_set_italic (dao, col, 1, col, 1);
		if (gtool->base.labels) {
			val_c = value_dup (val);
			switch (gtool->base.group_by) {
			case GNM_TOOL_GROUPED_BY_ROW:
				val->v_range.cell.a.col++;
				break;
			default:
				val->v_range.cell.a.row++;
				break;
			}
			dao_set_cell_expr (dao, col, 1,
					   gnm_expr_new_funcall1 (fd_index,
								  gnm_expr_new_constant (val_c)));
		} else {
			char *txt;

			switch (gtool->base.group_by) {
			case GNM_TOOL_GROUPED_BY_ROW:
				txt = g_strdup_printf (_("Row %d"), col);
				break;
			case GNM_TOOL_GROUPED_BY_COL:
				txt = g_strdup_printf (_("Column %d"), col);
				break;
			default:
				txt = g_strdup_printf (_("Area %d"), col);
				break;
			}
			dao_set_cell (dao, col, 1, txt);
			g_free (txt);
		}

		expr_data = gnm_expr_new_constant (val);

		if (ftool->exact)
			expr_if = gnm_expr_new_funcall2
				(fd_exact, gnm_expr_copy (expr_data),
				 make_cellref (- col, 0));
		else
			expr_if = gnm_expr_new_binary
				(gnm_expr_copy (expr_data),
				 GNM_EXPR_OP_EQUAL, make_cellref (- col, 0));

		expr_count = gnm_expr_new_funcall1 (fd_sum,
						    gnm_expr_new_funcall3
						    (fd_if, expr_if,
						     gnm_expr_new_constant (value_new_int (1)),
						     gnm_expr_new_constant (value_new_int (0))));

		if (ftool->percentage) {
			dao_set_format  (dao, col, 2, col, i_limit + 2, "0.0%");
			expr_count = gnm_expr_new_binary (expr_count,
							  GNM_EXPR_OP_DIV,
							  gnm_expr_new_binary
							  (gnm_expr_new_funcall1
							   (fd_rows, gnm_expr_copy (expr_data)),
							   GNM_EXPR_OP_MULT,
							  gnm_expr_new_funcall1
							   (fd_columns, expr_data)));
		} else
			gnm_expr_free (expr_data);

		for (i = 0; i < i_limit; i++, row++)
			dao_set_cell_array_expr (dao, col, row, gnm_expr_copy (expr_count));

		gnm_expr_free (expr_count);
	}

	gnm_func_dec_usage (fd_if);
	gnm_func_dec_usage (fd_sum);
	gnm_func_dec_usage (fd_index);
	gnm_func_dec_usage (fd_isblank);
	if (fd_rows != NULL)
		gnm_func_dec_usage (fd_rows);
	if (fd_columns != NULL)
		gnm_func_dec_usage (fd_columns);
	if (fd_exact != NULL)
		gnm_func_dec_usage (fd_exact);

	/* Create Chart if requested */
	if (ftool->chart != GNM_FREQ_TOOL_NO_CHART) {
		SheetObject *so;
		GogGraph     *graph;
		GogChart     *chart;
		GogPlot	     *plot;
		GogSeries    *series;
		GOData *cats;
		GOData *values;
		int ct;

		graph = g_object_new (GOG_TYPE_GRAPH, NULL);
		chart = GOG_CHART (gog_object_add_by_name2 (
						   GOG_OBJECT (graph), "Chart", NULL));
		plot = gog_plot_new_by_name ("GogBarColPlot");
		if (ftool->chart == GNM_FREQ_TOOL_BAR_CHART)
			go_object_toggle (plot, "horizontal");
		plot = (GogPlot *) gog_object_add_by_name2 (GOG_OBJECT (chart),
					"Plot", GOG_OBJECT (plot));

		cats = dao_go_data_vector (dao, 0, 2,
					     0, 2 + i_limit);

		for (ct = 1; ct < col; ct ++) {
			g_object_ref (cats);
			values = dao_go_data_vector (dao, ct, 2,
						     ct, 2 + i_limit);

			series = gog_plot_new_series (plot);
			gog_series_set_dim (series, 0, cats, NULL);
			gog_series_set_dim (series, 1, values, NULL);
		}
		g_object_unref (cats);

		so = sheet_object_graph_new (graph);
		g_object_unref (graph);

		dao_set_sheet_object (dao, 0, 1, so);
	}

	dao_redraw_respan (dao);

	return FALSE;
}

static void
gnm_frequency_tool_class_init (GnmFrequencyToolClass *klass)
{
	GObjectClass *gobject_class = G_OBJECT_CLASS (klass);
	GnmAnalysisToolClass *at_class = GNM_ANALYSIS_TOOL_CLASS (klass);

	gobject_class->set_property = gnm_frequency_tool_set_property;
	gobject_class->get_property = gnm_frequency_tool_get_property;

	gobject_class->finalize = gnm_frequency_tool_finalize;
	at_class->update_dao = gnm_frequency_tool_update_dao;
	at_class->update_descriptor = gnm_frequency_tool_update_descriptor;
	at_class->prepare_output_range = gnm_frequency_tool_prepare_output_range;
	at_class->format_output_range = gnm_frequency_tool_format_output_range;
	at_class->perform_calc = gnm_frequency_tool_perform_calc;

	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_PREDETERMINED,
		g_param_spec_boolean ("predetermined", NULL, NULL,
			FALSE, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_MAX,
		g_param_spec_double ("max", NULL, NULL,
			-GNM_MAX, GNM_MAX, 0.0, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_MIN,
		g_param_spec_double ("min", NULL, NULL,
			-GNM_MAX, GNM_MAX, 0.0, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_N,
		g_param_spec_int ("n", NULL, NULL,
			1, G_MAXINT, 1, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_PERCENTAGE,
		g_param_spec_boolean ("percentage", NULL, NULL,
			FALSE, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_EXACT,
		g_param_spec_boolean ("exact", NULL, NULL,
			FALSE, G_PARAM_READWRITE));
	g_object_class_install_property (gobject_class,
		FREQUENCY_PROP_CHART,
		g_param_spec_enum ("chart", NULL, NULL,
			GNM_FREQ_TOOL_CHART_TYPE, GNM_FREQ_TOOL_NO_CHART,
			G_PARAM_READWRITE));
}

GnmAnalysisTool *
gnm_frequency_tool_new (void)
{
	return g_object_new (GNM_TYPE_FREQUENCY_TOOL, NULL);
}
