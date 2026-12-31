/*
 * sheet-conditions.c: storage mechanism for conditional styles
 *
 * Copyright (C) 2020-2026 Morten Welinder (terra@gnome.org)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License as
 * published by the Free Software Foundation; either version 2 of the
 * License, or (at your option) version 3.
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

// The style condition system's dependency setup
//
//
//     GnmStyleCondDep #1 ------------+
//                                    |
//     GnmStyleCondDep #2 ------------+
//                                    +-------- CSGroupDep
//     GnmStyleCondDep #3 ------------+
//                                    |
//     GnmStyleCondDep #4 ------------+
//
// Each GnmStyleCondDep handles one GnmStyleCond with 0-2 condition expressions
// in it.  It has a position (see below) and is hooked into the dependency for
// just that single location.  The action of a GnmStyleCondDep being changed is
// simply to mark its CSGroupDep being changed.  (This is not the main dependency
// tracking mechanism.  However, when dynamic dependents are being created using
// condition evaluations, they will be hooked here.)
//
// The CSGroupDep is handling all ranges for which a certain GnmStyleConditions
// is in use (within a single sheet).  Its position and the position of all the
// GnmStyleCondDep below it is the top left corner of the first range.  It
// carries a single artificial expression consisting of ranges from all the
// expressions in the GnmStyleCondDep extended to account for all ranges.
// Example: style is for range C1:D9, so the position is C1.  Let the single
// expression be A1>0 (relative to C1).  The artificial expression will be
// A1:B9 and is the range that some cell in C1:C9 depends on.
//
// The dependency system will see A1 (irrelevant, for the GnmStyleCondDep) and
// A1:B9 (for the CSGroupDep) which is what really triggers changes.


#include <gnumeric-config.h>
#include <sheet-conditions.h>
#include <style-conditions.h>
#include <sheet.h>
#include <workbook-priv.h>
#include <application.h>
#include <sheet-style.h>
#include <ranges.h>
#include <expr.h>
#include <expr-impl.h>
#include <expr-name.h>
#include <value.h>
#include <func.h>
#include <mstyle.h>
#include <gutils.h>

// Do house keeping at the end of loading instead of repeatedly during.
// (Meant to be on; setting for debugging only.)
#define FAST_LOAD 1

// Short-circuit most work at exit time.
// (Meant to be on; setting for debugging only.)
#define FAST_EXIT 1

static gboolean debug_sheet_conds;

// ----------------------------------------------------------------------------

static guint csgd_get_dep_type (void);

typedef struct {
	GnmDependent base;
	GnmCellPos pos;
} CSGroupDep;

// A group is a collection of ranges that share conditional styling.  They
// need not share GnmStyle.
typedef struct {
	// Dependent that gets triggered by the dependents managing the
	// expressions inside the conditions.  (Must be first.)
	CSGroupDep dep;

	// The conditional styling
	GnmStyleConditions *conds;

	// The ranges
	GArray *ranges; // element-type: GnmRange
} CSGroup;

struct GnmSheetConditionsData_ {
	GHashTable *groups;
	gboolean needs_simplify;

	GHashTable *linked_conditions;

	gulong sig_being_loaded;
	gpointer sig_being_loaded_object;
};

static void update_group (CSGroup *g);

static void
cb_free_group (CSGroup *g)
{
	g_array_set_size (g->ranges, 0);
	update_group (g);

	g_array_free (g->ranges, TRUE);
	g_free (g);
}

static void
simplify_group (CSGroup *g)
{
	gnm_range_simplify (g->ranges);
	update_group (g);
}

static gboolean
sc_equal (GnmStyleConditions const *sca, GnmStyleConditions const *scb)
{
	return gnm_style_conditions_equal (sca, scb, FALSE);
}

static void
cb_being_loaded (Sheet *sheet)
{
	if (!sheet->workbook->being_loaded)
		sheet_conditions_simplify (sheet);
}

/**
 * sheet_conditions_init:
 * @sheet: the #Sheet to initialize
 *
 * Initializes the conditional styling data for @sheet and hooks it into the
 * workbook's load notification.
 **/
void
sheet_conditions_init (Sheet *sheet)
{
	GnmSheetConditionsData *cd;

	debug_sheet_conds = gnm_debug_flag ("sheet-conditions");

	cd = sheet->conditions = g_new0 (GnmSheetConditionsData, 1);
	cd->groups = g_hash_table_new_full
		(g_direct_hash, g_direct_equal,
		 NULL,
		 (GDestroyNotify)cb_free_group);

	cd->linked_conditions = g_hash_table_new
		((GHashFunc)gnm_style_conditions_hash,
		 (GCompareFunc)sc_equal);

	cd->sig_being_loaded_object = sheet->workbook;
	if (cd->sig_being_loaded_object) {
		cd->sig_being_loaded =
			g_signal_connect_swapped (G_OBJECT (cd->sig_being_loaded_object),
						  "notify::being-loaded",
						  G_CALLBACK (cb_being_loaded),
						  sheet);
		// We can't grab a ref to the workbook as that would introduce a ref loop.
		g_object_add_weak_pointer (cd->sig_being_loaded_object,
					   &cd->sig_being_loaded_object);
	}
}


/**
 * sheet_conditions_uninit:
 * @sheet: the #Sheet to clean up
 *
 * Releases the conditional styling data for @sheet, including its dependent
 * styles and linked conditions.
 **/
void
sheet_conditions_uninit (Sheet *sheet)
{
	GnmSheetConditionsData *cd = sheet->conditions;

	if (cd->sig_being_loaded_object) {
		g_signal_handler_disconnect (cd->sig_being_loaded_object, cd->sig_being_loaded);
		g_object_remove_weak_pointer (cd->sig_being_loaded_object,
					      &cd->sig_being_loaded_object);
		cd->sig_being_loaded = 0;
		cd->sig_being_loaded_object = NULL;
	}

	if (g_hash_table_size (cd->groups) > 0)
		g_warning ("Left-over conditional styling.");

	g_hash_table_destroy (cd->groups);
	cd->groups = NULL;

	g_hash_table_destroy (cd->linked_conditions);
	cd->linked_conditions = NULL;

	g_free (cd);
	sheet->conditions = NULL;
}

// ----------------------------------------------------------------------------

/**
 * sheet_conditions_share_conditions_add:
 * @conds: (transfer none): #GnmStyleConditions to add to the sheet's
 *   sharing table
 *
 * Returns: (transfer none) (nullable): Conditions equivalent to @conds, or
 * %NULL if @conds had not been seen before.
 */
GnmStyleConditions *
sheet_conditions_share_conditions_add (GnmStyleConditions *conds)
{
	Sheet *sheet = gnm_style_conditions_get_sheet (conds);
	GnmSheetConditionsData *cd = sheet->conditions;
	int n = 0;
	GnmStyleConditions *res = NULL;
	gpointer key, value;

	if (g_hash_table_lookup_extended (cd->linked_conditions, conds, &key, &value)) {
		res = conds = key;
		n = GPOINTER_TO_INT (value);
	}

	g_hash_table_insert (cd->linked_conditions,
			     conds,
			     GINT_TO_POINTER (n + 1));
	return res;
}

/**
 * sheet_conditions_share_conditions_remove:
 * @conds: (transfer none):
 *
 * This notifies the sheet conditions manager that one use of the shared
 * conditions has gone away.
 */
void
sheet_conditions_share_conditions_remove (GnmStyleConditions *conds)
{
	Sheet *sheet = gnm_style_conditions_get_sheet (conds);
	GnmSheetConditionsData *cd = sheet->conditions;
	int n = GPOINTER_TO_INT (g_hash_table_lookup (cd->linked_conditions, conds));

	if (n > 1)
		g_hash_table_insert (cd->linked_conditions,
				     conds,
				     GINT_TO_POINTER (n - 1));
	else if (n == 1)
		g_hash_table_remove (cd->linked_conditions, conds);
	else
		g_warning ("We're confused with sheet condition usage (%d).", n);
}

// ----------------------------------------------------------------------------

/**
 * sheet_conditions_simplify:
 * @sheet: the #Sheet to simplify
 *
 * Coalesces the ranges in every conditional styling group of @sheet that is
 * marked as needing simplification.
 **/
void
sheet_conditions_simplify (Sheet *sheet)
{
	GHashTableIter hiter;
	gpointer value;
	GnmSheetConditionsData *cd = sheet->conditions;

	if (!cd->needs_simplify)
		return;

	if (debug_sheet_conds)
		g_printerr ("Optimizing sheet conditions for %s\n",
			    sheet->name_unquoted);

	g_hash_table_iter_init (&hiter, cd->groups);
	while (g_hash_table_iter_next (&hiter, NULL, &value)) {
		CSGroup *g = value;
		simplify_group (g);
	}
	cd->needs_simplify = FALSE;
}

/**
 * sheet_conditions_dump:
 * @sheet: the #Sheet to dump
 *
 * Writes a debugging dump of the conditional styling of @sheet to standard
 * error.
 **/
void
sheet_conditions_dump (Sheet *sheet)
{
	GnmSheetConditionsData *cd = sheet->conditions;
	GHashTableIter hiter;
	gpointer value;
	int N = 0;

	g_printerr ("Conditional styling for sheet %s:\n", sheet->name_unquoted);
	g_hash_table_iter_init (&hiter, cd->groups);
	while (g_hash_table_iter_next (&hiter, NULL, &value)) {
		CSGroup *g = value;
		unsigned ui, ri;
		GPtrArray const *ga;
		GnmCellPos const *pos;
		char *s;
		GnmParsePos pp;

		if (N > 0)
			g_printerr ("\n");

		pos = gnm_style_conditions_get_pos (g->conds);
		g_printerr ("  Conditions at %s\n",
			    pos ? cellpos_as_string (pos) : "-");
		ga = gnm_style_conditions_details (g->conds);
		for (ui = 0; ui < (ga ? ga->len : 0u); ui++) {
			GnmStyleCond *sc = g_ptr_array_index (ga, ui);
			char *s = gnm_style_cond_as_string (sc);
			g_printerr ("    [%d] %s\n", ui, s);
			g_free (s);
		}

		g_printerr ("  Ranges:\n");
		for (ri = 0; ri < g->ranges->len; ri++) {
			GnmRange *r = &g_array_index (g->ranges, GnmRange, ri);
			g_printerr ("    [%d] %s\n", ri, range_as_string (r));
		}

		g_printerr ("  Dependent expression:\n");
		parse_pos_init_dep (&pp, &g->dep.base);
		s = gnm_expr_top_as_string (g->dep.base.texpr,
					    &pp,
					    sheet_get_conventions (sheet));
		g_printerr ("    %s\n", s);
		g_free (s);

		N++;
	}
}

// ----------------------------------------------------------------------------

static CSGroup *
find_group (GnmSheetConditionsData *cd, GnmStyle *style)
{
	GnmStyleConditions const *conds = gnm_style_get_conditions (style);
	return g_hash_table_lookup (cd->groups, conds);
}


/**
 * sheet_conditions_add:
 * @sheet: the #Sheet to modify
 * @r: the range to which the conditional style applies
 * @style: (transfer none): the style holding the conditions
 *
 * Adds @r to the conditional styling group associated with the conditions of
 * @style, creating the group if necessary.
 **/
void
sheet_conditions_add (Sheet *sheet, GnmRange const *r, GnmStyle *style)
{
	GnmSheetConditionsData *cd = sheet->conditions;
	CSGroup *g;

	if (FAST_EXIT && sheet->being_destructed)
		return;

	g = find_group (cd, style);
	if (!g) {
		g = g_new0 (CSGroup, 1);
		g->dep.base.flags = csgd_get_dep_type ();
		g->dep.base.sheet = sheet;
		g->conds = gnm_style_get_conditions (style);
		g->ranges = g_array_new (FALSE, FALSE, sizeof (GnmRange));
		g_hash_table_insert (cd->groups, g->conds, g);
	}

	g_array_append_val (g->ranges, *r);
	if (g->ranges->len > 1) {
		if (FAST_LOAD && sheet->workbook && sheet->workbook->being_loaded)
			cd->needs_simplify = TRUE;
		else
			simplify_group (g);
	} else
		update_group (g);
}

/**
 * sheet_conditions_remove:
 * @sheet: the #Sheet to modify
 * @r: the range from which to remove the conditional style
 * @style: (transfer none): the style holding the conditions
 *
 * Removes the overlap between @r and the conditional styling group
 * associated with the conditions of @style.
 **/
void
sheet_conditions_remove (Sheet *sheet, GnmRange const *r, GnmStyle *style)
{
	GnmSheetConditionsData *cd = sheet->conditions;
	CSGroup *g;
	unsigned ri;

	if (FAST_EXIT && sheet->being_destructed) {
		g_hash_table_remove_all (cd->groups);
		return;
	}

	if (!range_valid (r)) {
		// Inverted range, probably related to style in a tile that
		// extended past the sheet
		return;
	}

	//g_printerr ("Removing style %p from %s\n", style, range_as_string (r));
	g = find_group (cd, style);
	if (!g) {
		g_warning ("Removing conditional style we don't have?");
		return;
	}

	for (ri = 0; ri < g->ranges->len; ri++) {
		GnmRange *r2 = &g_array_index (g->ranges, GnmRange, ri);
		GnmRange rest[4];
		int n = 0;

		if (!range_overlap (r, r2))
			continue;

		if (r->start.col > r2->start.col) {
			// Keep a section to the left
			rest[n] = *r2;
			rest[n].end.col = r->start.col - 1;
			n++;
		}
		if (r->end.col < r2->end.col) {
			// Keep a section to the right
			rest[n] = *r2;
			rest[n].start.col = r->end.col + 1;
			n++;
		}
		if (r->start.row > r2->start.row) {
			// Keep a section above
			rest[n] = *r2;
			rest[n].end.row = r->start.row - 1;
			n++;
			}
		if (r->end.row < r2->end.row) {
			// Keep a section below
			rest[n] = *r2;
			rest[n].start.row = r->end.row + 1;
			n++;
		}

		if (n == 0) {
			g_array_remove_index (g->ranges, ri);
			ri--;  // Counter-act loop increment
			if (g->ranges->len == 0) {
				g_hash_table_remove (cd->groups, g->conds);
				g = NULL;
				break;
			}
		} else {
			*r2 = rest[0];
			g_array_append_vals (g->ranges, rest + 1, n - 1);
		}
	}

	if (FAST_LOAD && sheet->workbook && sheet->workbook->being_loaded)
		cd->needs_simplify = TRUE;
	else if (g)
		simplify_group (g);
}

// ----------------------------------------------------------------------------

// ----------------------------------------------------------------------------

static void
set_group_pos_and_expr (CSGroup *g, const GnmCellPos *pos, GnmExprTop const *texpr)
{
	GnmDependent *dep = &g->dep.base;

	if (dependent_is_linked (dep))
		dependent_unlink (dep);
	if (texpr != dep->texpr)
		dependent_set_expr (dep, texpr);
	g->dep.pos = *pos;
	if (texpr)
		dependent_link (dep);
}

typedef struct {
	GnmEvalPos epos;
	GnmExprList *deps;
	GnmRange const *r;
	Sheet *sheet;
} CollectGroupDepsState;

typedef enum {
	CGD_NO_FLAGS = 0,
	CGD_NON_SCALAR = 1,
} CollectGroupDefsFlags;


static void
collect_group_deps_rr (GnmRangeRef const *rr, CollectGroupDepsState *state,
		       CollectGroupDefsFlags flags)
{
	GnmRangeRef rr1, rr2;
	Sheet *a_sheet = eval_sheet (rr->a.sheet, state->sheet);
	Sheet *b_sheet = eval_sheet (rr->b.sheet, a_sheet);
	GnmRange r;
	int col, row;
	gboolean found = FALSE;
	int W = range_width (state->r);
	int H = range_height (state->r);

	if (a_sheet == state->sheet &&
	    rr->a.col_relative && rr->a.col == 0 &&
	    rr->a.row_relative && rr->a.row == 0 &&
	    b_sheet == state->sheet &&
	    rr->b.col_relative && rr->b.col == 0 &&
	    rr->b.row_relative && rr->b.row == 0) {
		// Ignore references to the cell itself -- the recalc
		// dependency is enough to update everything.
		if (debug_sheet_conds)
			g_printerr ("Self reference\n");
		return;
	}

	// Inspiration from value_intersection:
	gnm_rangeref_normalize (rr, &state->epos, &a_sheet, &b_sheet, &r);

	if (flags & CGD_NON_SCALAR)
		goto everything;

	if (eval_pos_is_array_context (&state->epos))
		goto everything; // Potential implicit iteration -- bail

	// The intersection below produces an absolute reference based on
	// the first cell, which is wrong for the other cells if any part
	// of the reference is relative.
	if (rr->a.col_relative || rr->a.row_relative ||
	    rr->b.col_relative || rr->b.row_relative)
		goto everything;

	if (!(a_sheet == b_sheet || b_sheet == NULL))
		return; // An error

	col = state->epos.eval.col;
	row = state->epos.eval.row;

	if (range_is_singleton (&r)) {
		col = r.start.col;
		row = r.start.row;
		found = TRUE;
	} else if (r.start.row == r.end.row &&
		   r.start.col <= col && col + (W - 1) <= r.end.col) {
		row = r.start.row;
		found = TRUE;
	} else if (r.start.col == r.end.col &&
		   r.start.row <= row && row + (H - 1) <= r.end.row) {
		col = r.start.col;
		found = TRUE;
	}
	if (!found)
		goto everything;

	// Intersection.  The range is equivalent to a single cell
	gnm_cellref_init (&rr1.a, a_sheet, col, row, FALSE);
	rr1.b = rr1.a;
	rr = &rr1;

everything:
	if (!(a_sheet == b_sheet || b_sheet == NULL)) {
		if (debug_sheet_conds)
			g_printerr ("Ignoring 3d reference for conditional style.\n");
		return;
	}

	// Ignore wrapping for now.
	rr2 = *rr;
	if (rr->b.col_relative)
		rr2.b.col += W - 1;
	if (rr->b.row_relative)
		rr2.b.row += H - 1;

	// Don't include sheet if we don't have to.  This makes
	// debugging output easier to read.
	if (a_sheet == state->sheet && b_sheet == state->sheet)
		rr2.a.sheet = rr2.b.sheet = NULL;

	state->deps = gnm_expr_list_prepend
		(state->deps,
		 gnm_expr_new_constant
		 (value_new_cellrange_unsafe (&rr2.a, &rr2.b)));
}

static void
collect_group_deps (GnmExpr const *expr, CollectGroupDepsState *state,
		    CollectGroupDefsFlags flags)
{
	switch (gnm_expr_get_oper (expr)) {
	case GNM_EXPR_OP_CONSTANT: {
		GnmValue const *cst = gnm_expr_get_constant (expr);
		if (VALUE_IS_CELLRANGE (cst))
			collect_group_deps_rr (value_get_rangeref (cst),
					       state, flags);
		return;
	}

	case GNM_EXPR_OP_NAME: {
		GnmNamedExpr const *nexpr = gnm_expr_get_name (expr);
		state->deps = gnm_expr_list_prepend
			(state->deps,
			 gnm_expr_copy (expr));
		if (expr_name_is_active (nexpr))
			collect_group_deps (nexpr->texpr->expr, state, flags);
		return;
	}

	case GNM_EXPR_OP_CELLREF: {
		GnmCellRef const *cr = gnm_expr_get_cellref (expr);
		GnmRangeRef rr;
		rr.a = *cr;
		rr.b = *cr;
		rr.b.sheet = NULL;
		collect_group_deps_rr (&rr, state, flags);
		return;
	}
	default:
		break;
	}

	// Otherwise... descend into subexpressions
	switch (gnm_expr_get_oper (expr)) {
	case GNM_EXPR_OP_RANGE_CTOR:
	case GNM_EXPR_OP_INTERSECT:
		collect_group_deps (gnm_expr_get_binary_l (expr), state, flags);
		collect_group_deps (gnm_expr_get_binary_r (expr), state, flags);
		return;

	case GNM_EXPR_OP_ANY_BINARY:
		if (!eval_pos_is_array_context (&state->epos))
			flags &= ~CGD_NON_SCALAR;
		collect_group_deps (gnm_expr_get_binary_l (expr), state, flags);
		collect_group_deps (gnm_expr_get_binary_r (expr), state, flags);
		return;

	case GNM_EXPR_OP_ANY_UNARY:
		if (!eval_pos_is_array_context (&state->epos))
			flags &= ~CGD_NON_SCALAR;
		collect_group_deps (gnm_expr_get_unary (expr), state, flags);
		return;

	case GNM_EXPR_OP_FUNCALL: {
		GnmFunc const *func = gnm_expr_get_func_def (expr);
		int i, argc;
		GnmExprConstPtr const *argv = gnm_expr_get_func_argv (expr, &argc);
		CollectGroupDefsFlags pass = flags & CGD_NO_FLAGS;

		if (gnm_func_get_flags (func) & GNM_FUNC_IS_PLACEHOLDER)
			break;

		for (i = 0; i < argc; i++) {
			char t = gnm_func_get_arg_type (func, i);
			CollectGroupDefsFlags extra =
				(t == 'A' || t == 'r' || t == '?')
				? CGD_NON_SCALAR
				: CGD_NO_FLAGS;
			collect_group_deps (argv[i], state,
					    pass | extra);
		}
		return;
	}

	case GNM_EXPR_OP_SET: {
		int i, argc;
		GnmExprConstPtr const *argv = gnm_expr_get_set (expr, &argc);
		for (i = 0; i < argc; i++)
			collect_group_deps (argv[i], state, flags);
		return;
	}

	case GNM_EXPR_OP_ARRAY_CORNER:
		collect_group_deps (expr->array_corner.expr, state,
				    flags | CGD_NON_SCALAR);
		return;

	default:
		return;
	}
}



static void
update_group (CSGroup *g)
{
	GnmCellPos const *pos;
	GnmExprTop const *texpr;
	GPtrArray const *ga;
	CollectGroupDepsState state;
	unsigned ui;

	if (g->ranges->len == 0) {
		dependent_set_expr (&g->dep.base, NULL);
		return;
	}

	// If we are finalizing the sheet, just get out.
	if (g->dep.base.sheet->deps == NULL)
		return;

	pos = &g_array_index (g->ranges, GnmRange, 0).start;
	gnm_style_conditions_set_pos (g->conds, pos);

	state.deps = NULL;
	state.sheet = g->dep.base.sheet;
	ga = gnm_style_conditions_details (g->conds);
	for (ui = 0; ui < (ga ? ga->len : 0u); ui++) {
		GnmStyleCond *cond = g_ptr_array_index (ga, ui);
		unsigned ix;
		for (ix = 0; ix < G_N_ELEMENTS (cond->deps); ix++) {
			GnmExprTop const *te = gnm_style_cond_get_expr (cond, ix);
			unsigned ri;
			if (!te)
				continue;

			eval_pos_init_dep (&state.epos, &cond->deps[ix].base);
			for (ri = 0; ri < g->ranges->len; ri++) {
				state.r = &g_array_index (g->ranges, GnmRange, ri);
				state.epos.eval = state.r->start;
				collect_group_deps (te->expr, &state, CGD_NO_FLAGS);
			}
		}
	}

	if (state.deps == NULL)
		texpr = gnm_expr_top_new_constant (value_new_error_REF (NULL));
	else {
		GnmFunc *f = gnm_func_lookup ("SUM", NULL);
		texpr = gnm_expr_top_new (gnm_expr_new_funcall (f, state.deps));
	}
	set_group_pos_and_expr (g, pos, texpr);
	gnm_expr_top_unref (texpr);
}

// ----------------------------------------------------------------------------

static void
csgd_eval (GnmDependent *dep)
{
	// Nothing yet
}

static void
csgd_changed (GnmDependent *dep, GPtrArray *extra)
{
	CSGroupDep *gd = (CSGroupDep *)dep;
	CSGroup *g = (CSGroup *)gd; // Since the dep is first
	Sheet *sheet = dep->sheet;
	unsigned ri;

	if (debug_sheet_conds) {
		g_printerr ("Changed CSGroup/%p\n", (void *)dep);
	}

	for (ri = 0; ri < g->ranges->len; ri++) {
		GnmRange *r = &g_array_index (g->ranges, GnmRange, ri);
		sheet_range_unrender (sheet, r);
		// FIXME:
		// sheet_range_calc_spans ???
		sheet_queue_redraw_range (sheet, r);
	}
}

static GnmCellPos *
csgd_pos (GnmDependent const *dep)
{
	return &((CSGroupDep *)dep)->pos;
}

static void
csgd_debug_name (GnmDependent const *dep, GString *target)
{
	g_string_append_printf (target, "CSGroup/%p", (void *)dep);
}


// ----------------------------------------------------------------------------
// Rewriting conditions when cells move.
//
// A GnmStyleConditions may be shared between areas, and undo information and
// clipboards may hold on to it, so it is never changed.  Instead, areas whose
// expressions need to change get a new one.

typedef struct {
	Sheet *sheet;
	GnmRange range;
	GnmStyleConditions *conds;
} CondArea;

static void
cond_area_free (CondArea *a)
{
	g_object_unref (a->sheet);
	g_object_unref (a->conds);
	g_free (a);
}

static CondArea *
cond_area_new (Sheet *sheet, GnmRange const *r, GnmStyleConditions *conds)
{
	CondArea *a = g_new (CondArea, 1);
	a->sheet = g_object_ref (sheet);
	a->range = *r;
	a->conds = g_object_ref (conds);
	return a;
}

static void
cond_area_apply (CondArea const *a)
{
	GnmStyle *style;

	if (a->sheet->deps == NULL || a->sheet->being_invalidated)
		return;

	style = gnm_style_new ();
	gnm_style_set_conditions (style, g_object_ref (a->conds));
	sheet_style_apply_range (a->sheet, &a->range, style);
	sheet_range_unrender (a->sheet, &a->range);
	sheet_queue_redraw_range (a->sheet, &a->range);
}

// Where formatted cells have to be told apart
typedef struct {
	GnmRange const *area;
	GnmExprRelocateInfo const *rinfo;
	GArray *cols, *rows;
} CondCuts;

static void
add_cut (GArray *cuts, int x, int first, int last)
{
	if (x > first && x <= last)
		g_array_append_val (cuts, x);
}

// The behaviour changes where the referenced cell, at an offset of @dcol and
// @drow from the formatted cell, enters or leaves the moving region.
static void
add_cuts (CondCuts *cc, int dcol, int drow)
{
	GnmRange const *o = &cc->rinfo->origin;
	GnmRange const *a = cc->area;

	add_cut (cc->cols, o->start.col - dcol, a->start.col, a->end.col);
	add_cut (cc->cols, o->end.col + 1 - dcol, a->start.col, a->end.col);
	add_cut (cc->rows, o->start.row - drow, a->start.row, a->end.row);
	add_cut (cc->rows, o->end.row + 1 - drow, a->start.row, a->end.row);
}

static void
add_ref_cuts (CondCuts *cc, GnmCellRef const *ref)
{
	// For an absolute reference the offset is irrelevant: the cuts are
	// superfluous, but harmless.
	add_cuts (cc,
		  ref->col_relative ? ref->col : 0,
		  ref->row_relative ? ref->row : 0);
}

static GnmExpr const *
cb_cond_cuts (GnmExpr const *expr, GnmExprWalk *data)
{
	CondCuts *cc = data->user;
	GnmCellRef const *cr = gnm_expr_get_cellref (expr);
	GnmValue const *v;

	if (cr != NULL)
		add_ref_cuts (cc, cr);
	else if ((v = gnm_expr_get_constant (expr)) != NULL &&
		 VALUE_IS_CELLRANGE (v)) {
		add_ref_cuts (cc, &v->v_range.cell.a);
		add_ref_cuts (cc, &v->v_range.cell.b);
	}

	return NULL;
}

static int
cb_int_compare (gconstpointer a, gconstpointer b)
{
	return *(int const *)a - *(int const *)b;
}

// The expressions of @conds as they would become for the formatted cell at
// @col,@row.  Unchanged expressions are returned as they are.
static GPtrArray *
relocate_exprs (Sheet *sheet, GnmStyleConditions *conds, int col, int row,
		GnmExprRelocateInfo const *rinfo)
{
	GPtrArray const *ga = gnm_style_conditions_details (conds);
	GPtrArray *res = g_ptr_array_new ();
	GnmExprRelocateInfo local = *rinfo;
	unsigned ui, ix;

	parse_pos_init (&local.pos, sheet->workbook, sheet, col, row);

	for (ui = 0; ui < (ga ? ga->len : 0u); ui++) {
		GnmStyleCond *cond = g_ptr_array_index (ga, ui);
		for (ix = 0; ix < 2; ix++) {
			GnmExprTop const *te = gnm_style_cond_get_expr (cond, ix);
			GnmExprTop const *newte = NULL;
			if (te) {
				newte = gnm_expr_top_relocate (te, &local, FALSE);
				if (!newte) {
					gnm_expr_top_ref (te);
					newte = te;
				}
			}
			g_ptr_array_add (res, (gpointer)newte);
		}
	}

	return res;
}

static void
exprs_free (GPtrArray *exprs)
{
	unsigned ui;

	for (ui = 0; ui < exprs->len; ui++)
		if (g_ptr_array_index (exprs, ui))
			gnm_expr_top_unref (g_ptr_array_index (exprs, ui));
	g_ptr_array_free (exprs, TRUE);
}

static gboolean
exprs_equal (GPtrArray const *a, GPtrArray const *b)
{
	unsigned ui;

	for (ui = 0; ui < a->len; ui++) {
		GnmExprTop const *ta = g_ptr_array_index (a, ui);
		GnmExprTop const *tb = g_ptr_array_index (b, ui);
		if (ta && !gnm_expr_top_equal (ta, tb))
			return FALSE;
	}

	return TRUE;
}

// Give the cells of @piece a new conditions object holding @exprs, unless
// that is what they have already.
static void
set_area_exprs (Sheet *sheet, GnmStyleConditions *conds,
		GnmRange const *piece, GPtrArray const *exprs)
{
	GPtrArray const *ga = gnm_style_conditions_details (conds);
	GnmStyleConditions *res;
	CondArea *area;
	gboolean changed = FALSE;
	unsigned ui, ix;

	for (ui = 0; ui < exprs->len; ui++) {
		GnmStyleCond *cond = g_ptr_array_index (ga, ui / 2);
		GnmExprTop const *te = gnm_style_cond_get_expr (cond, ui % 2);
		if (te && !gnm_expr_top_equal (te, g_ptr_array_index (exprs, ui)))
			changed = TRUE;
	}
	if (!changed)
		return;

	res = gnm_style_conditions_new (sheet);
	for (ui = 0; ui < ga->len; ui++) {
		GnmStyleCond *cond = g_boxed_copy
			(gnm_style_cond_get_type (),
			 g_ptr_array_index (ga, ui));
		for (ix = 0; ix < 2; ix++)
			if (g_ptr_array_index (exprs, 2 * ui + ix))
				gnm_style_cond_set_expr
					(cond,
					 g_ptr_array_index (exprs, 2 * ui + ix),
					 ix);
		gnm_style_conditions_insert (res, cond, -1);
		gnm_style_cond_free (cond);
	}

	area = cond_area_new (sheet, piece, res);
	cond_area_apply (area);
	cond_area_free (area);
	g_object_unref (res);
}

// The cuts separate most cells that need different expressions.  Not all: a
// relative end of a range that gets clipped to deleted rows needs a different
// offset in every cell.  So compare the corners and subdivide until they
// agree.
static void
relocate_piece (CondArea const *a, GnmRange const *piece,
		GnmExprRelocateInfo const *rinfo)
{
	GPtrArray *tl, *tr, *bl, *br;
	gboolean split_cols, split_rows;

	// Cells that are pushed off the sheet are lost
	if (a->sheet == rinfo->origin_sheet &&
	    range_contains (&rinfo->origin,
			    piece->start.col, piece->start.row) &&
	    (piece->start.col + rinfo->col_offset >=
	     gnm_sheet_get_max_cols (rinfo->target_sheet) ||
	     piece->start.row + rinfo->row_offset >=
	     gnm_sheet_get_max_rows (rinfo->target_sheet)))
		return;

	tl = relocate_exprs (a->sheet, a->conds,
			     piece->start.col, piece->start.row, rinfo);
	tr = relocate_exprs (a->sheet, a->conds,
			     piece->end.col, piece->start.row, rinfo);
	bl = relocate_exprs (a->sheet, a->conds,
			     piece->start.col, piece->end.row, rinfo);
	br = relocate_exprs (a->sheet, a->conds,
			     piece->end.col, piece->end.row, rinfo);

	split_cols = !exprs_equal (tl, tr) || !exprs_equal (bl, br);
	split_rows = !exprs_equal (tl, bl) || !exprs_equal (tr, br);

	if (split_cols) {
		GnmRange half = *piece;
		half.end.col = (piece->start.col + piece->end.col) / 2;
		relocate_piece (a, &half, rinfo);
		half.start.col = half.end.col + 1;
		half.end.col = piece->end.col;
		relocate_piece (a, &half, rinfo);
	} else if (split_rows) {
		GnmRange half = *piece;
		half.end.row = (piece->start.row + piece->end.row) / 2;
		relocate_piece (a, &half, rinfo);
		half.start.row = half.end.row + 1;
		half.end.row = piece->end.row;
		relocate_piece (a, &half, rinfo);
	} else
		set_area_exprs (a->sheet, a->conds, piece, tl);

	exprs_free (tl);
	exprs_free (tr);
	exprs_free (bl);
	exprs_free (br);
}

static void
relocate_area (CondArea const *a, GnmExprRelocateInfo const *rinfo)
{
	GPtrArray const *ga = gnm_style_conditions_details (a->conds);
	CondCuts cc;
	unsigned ui, ix, ci, ri;
	int x;

	// A deleted sheet affects all the formatted cells alike.
	if (rinfo->reloc_type == GNM_EXPR_RELOCATE_INVALIDATE_SHEET) {
		relocate_piece (a, &a->range, rinfo);
		return;
	}

	cc.area = &a->range;
	cc.rinfo = rinfo;
	cc.cols = g_array_new (FALSE, FALSE, sizeof (int));
	cc.rows = g_array_new (FALSE, FALSE, sizeof (int));

	x = a->range.start.col;
	g_array_append_val (cc.cols, x);
	x = a->range.start.row;
	g_array_append_val (cc.rows, x);

	// The formatted cells themselves may be split by the moving region,
	// or by the edge of the sheet they are moving towards.
	add_cuts (&cc, 0, 0);
	add_cut (cc.cols,
		 gnm_sheet_get_max_cols (rinfo->target_sheet) - rinfo->col_offset,
		 a->range.start.col, a->range.end.col);
	add_cut (cc.rows,
		 gnm_sheet_get_max_rows (rinfo->target_sheet) - rinfo->row_offset,
		 a->range.start.row, a->range.end.row);
	for (ui = 0; ui < (ga ? ga->len : 0u); ui++) {
		GnmStyleCond *cond = g_ptr_array_index (ga, ui);
		for (ix = 0; ix < 2; ix++) {
			GnmExprTop const *te = gnm_style_cond_get_expr (cond, ix);
			if (te)
				gnm_expr_walk (te->expr, cb_cond_cuts, &cc);
		}
	}

	g_array_sort (cc.cols, cb_int_compare);
	g_array_sort (cc.rows, cb_int_compare);

	for (ci = 0; ci < cc.cols->len; ci++) {
		for (ri = 0; ri < cc.rows->len; ri++) {
			GnmRange piece;

			piece.start.col = g_array_index (cc.cols, int, ci);
			piece.start.row = g_array_index (cc.rows, int, ri);
			piece.end.col = ci + 1 < cc.cols->len
				? g_array_index (cc.cols, int, ci + 1) - 1
				: a->range.end.col;
			piece.end.row = ri + 1 < cc.rows->len
				? g_array_index (cc.rows, int, ri + 1) - 1
				: a->range.end.row;
			// Duplicate cuts give empty pieces
			if (piece.end.col >= piece.start.col &&
			    piece.end.row >= piece.start.row)
				relocate_piece (a, &piece, rinfo);
		}
	}

	g_array_free (cc.cols, TRUE);
	g_array_free (cc.rows, TRUE);
}

static void
cond_undo (GSList *areas)
{
	g_slist_foreach (areas, (GFunc)cond_area_apply, NULL);
}

static void
cond_undo_free (GSList *areas)
{
	g_slist_free_full (areas, (GDestroyNotify)cond_area_free);
}

static GOUndo *
csgd_relocate_all (GnmExprRelocateInfo const *rinfo)
{
	GList *wbs = g_list_copy (gnm_app_workbook_list ()), *l;
	GSList *areas = NULL, *a;
	Workbook *wb = rinfo->origin_sheet->workbook;

	// A sheet need not belong to a workbook; previews' sheets do not.
	if (wb && !g_list_find (wbs, wb))
		wbs = g_list_prepend (wbs, wb);

	// Collect first since applying styles changes the groups
	for (l = wbs; l; l = l->next) {
		WORKBOOK_FOREACH_SHEET ((Workbook *)l->data, sheet, {
			GHashTableIter hiter;
			gpointer value;

			if (sheet->being_invalidated)
				continue;
			g_hash_table_iter_init (&hiter,
						sheet->conditions->groups);
			while (g_hash_table_iter_next (&hiter, NULL, &value)) {
				CSGroup *g = value;
				unsigned ri;
				for (ri = 0; ri < g->ranges->len; ri++)
					areas = g_slist_prepend
						(areas, cond_area_new
						 (sheet,
						  &g_array_index (g->ranges,
								  GnmRange, ri),
						  g->conds));
			}
		});
	}

	for (a = areas; a; a = a->next)
		relocate_area (a->data, rinfo);

	// The groups' own expressions are derived from the conditions and
	// from any names they use.
	for (l = wbs; l; l = l->next) {
		WORKBOOK_FOREACH_SHEET ((Workbook *)l->data, sheet, {
			GHashTableIter hiter;
			gpointer value;

			if (sheet->being_invalidated)
				continue;
			g_hash_table_iter_init (&hiter,
						sheet->conditions->groups);
			while (g_hash_table_iter_next (&hiter, NULL, &value))
				update_group (value);
		});
	}

	g_list_free (wbs);

	// Undo restores every area, changed or not: the operation that moves
	// things back rewrites conditions too.
	return areas
		? go_undo_unary_new (areas,
				     (GOUndoUnaryFunc)cond_undo,
				     (GFreeFunc)cond_undo_free)
		: NULL;
}

static DEPENDENT_MAKE_TYPE(csgd, .relocate_all = csgd_relocate_all, .eval = csgd_eval, .changed = csgd_changed, .pos = csgd_pos, .debug_name =  csgd_debug_name)
