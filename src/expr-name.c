/*
 * expr-name.c: Supported named expressions
 *
 * Author:
 *    Jody Goldberg <jody@gnome.org>
 *
 * Based on work by:
 *    Michael Meeks <michael@ximian.com>
 */

#include <gnumeric-config.h>
#include <glib/gi18n-lib.h>
#include <string.h>
#include <gnumeric.h>
#include <expr-name.h>

#include <dependent.h>
#include <value.h>
#include <workbook.h>
#include <expr.h>
#include <sheet.h>
#include <ranges.h>
#include <gutils.h>
#include <sheet-style.h>

#include <goffice/goffice.h>


static gboolean
expr_name_validate_r1c1 (const char *name)
{
	const char *p = name;
	gint i;

	if (p[0] != 'R' && p[0] != 'r')
		return TRUE;
	p++;
	/* no need to worry about [] since they are not alphanumeric */
	for (i = 0; p[0] && g_ascii_isdigit (p[0]); p = g_utf8_next_char (p))
		i++;
	if (i==0)
		return TRUE;
	if (p[0] != 'C' && p[0] != 'c')
		return TRUE;
	p++;
	for (i = 0; p[0] && g_ascii_isdigit (p[0]); p = g_utf8_next_char (p))
		i++;
	if (i==0)
		return TRUE;
	return (p[0] != '\0');
}

static gboolean
expr_name_validate_a1 (const char *name)
{
	const char *p = name;
	gint i;

	for (i = 0; *p && g_ascii_isalpha (p[0]);
	     p = g_utf8_next_char (p))
		i++;
	if (i==0 || i>4) /* We want to allow "total2010" and it   */
		         /* is unlikely to have more than  456976 */
		         /* columns  atm */
		return TRUE;
	for (i = 0; *p && g_ascii_isdigit (p[0]);
	     p = g_utf8_next_char (p))
		i++;
	if (i==0)
		return TRUE;
	return (*p != '\0');
}

/**
 * expr_name_validate:
 * @name: tentative name
 *
 * Returns: %TRUE if the given name is valid, %FALSE otherwise.
 */
gboolean
expr_name_validate (const char *name)
{
	const char *p;
	GnmValue *v;

	g_return_val_if_fail (name != NULL, FALSE);

	if (name[0] == 0)
		return FALSE;

	v = value_new_from_string (VALUE_BOOLEAN, name, NULL, TRUE);
	if (!v)
		v = value_new_from_string (VALUE_BOOLEAN, name, NULL, FALSE);
	if (v) {
		value_release (v);
		return FALSE;
	}

	/* Hmm...   Now what?  */
	if (!g_unichar_isalpha (g_utf8_get_char (name)) &&
	    name[0] != '_')
		return FALSE;

	for (p = name; *p; p = g_utf8_next_char (p)) {
		if (!g_unichar_isalnum (g_utf8_get_char (p)) &&
		    p[0] != '_')
			return FALSE;
	}

	/* Make sure it's not A1 etc.*/
	/* Note that we can't use our regular parsers */
	/* since we also have to avoid names that may become */
	/* sensible when the sheet size changes. */
	if (!expr_name_validate_a1 (name))
		return FALSE;

	/* What about R1C1?  */
	if (!expr_name_validate_r1c1 (name))
		return FALSE;

	return TRUE;
}


static void
cb_nexpr_remove (GnmNamedExpr *nexpr)
{
	g_return_if_fail (nexpr->scope != NULL);

	nexpr->scope = NULL;
	expr_name_set_expr (nexpr, NULL);
	expr_name_unref (nexpr);
}

static void
cb_collect_name_deps (gpointer key, G_GNUC_UNUSED gpointer value,
		      gpointer user_data)
{
	GSList **list = user_data;
	*list = g_slist_prepend (*list, key);
}

static GSList *
expr_name_unlink_deps (GnmNamedExpr *nexpr)
{
	GSList *ptr, *deps = NULL;

	if (nexpr->dependents == NULL)
		return NULL;

	g_hash_table_foreach (nexpr->dependents, cb_collect_name_deps, &deps);

	/* pull them out */
	for (ptr = deps ; ptr != NULL ; ptr = ptr->next) {
		GnmDependent *dep = ptr->data;
		if (dependent_is_linked (dep))
			dependent_unlink (dep);
	}
	return deps;
}

static void
expr_name_relink_deps (GnmNamedExpr *nexpr)
{
	GSList *deps = NULL;

	if (nexpr->dependents == NULL)
		return;

	g_hash_table_foreach (nexpr->dependents, cb_collect_name_deps, &deps);
	dependents_link (deps);
	g_slist_free (deps);
}

static guint
fake_go_string_hash (gconstpointer s_)
{
	const GOString *s = s_;
	return g_str_hash (s->str);
}

static gboolean
fake_go_string_equal (gconstpointer a_, gconstpointer b_)
{
	const GOString *a = a_;
	const GOString *b = b_;
	return g_str_equal (a->str, b->str);
}


struct GnmNamedExprCollection_ {
	/* all the defined names */
	GHashTable *names;

	/* <private> */
	unsigned ref_count;     /* boxed type */
};

/**
 * gnm_named_expr_collection_new:
 *
 * Returns: (transfer full): the newly allocated #GnmNamedExprCollection.
 **/
GnmNamedExprCollection *
gnm_named_expr_collection_new (void)
{
	GnmNamedExprCollection *res = g_new (GnmNamedExprCollection, 1);

	res->names = g_hash_table_new_full
		(fake_go_string_hash, fake_go_string_equal,
		 NULL, (GDestroyNotify) cb_nexpr_remove);
	res->ref_count = 1;

	return res;
}

/**
 * gnm_named_expr_collection_unref:
 * @names: (transfer full) (nullable): The collection of names
 *
 * Frees names defined in the local scope.
 * NOTE : THIS DOES NOT INVALIDATE NAMES THAT REFER
 *        TO THIS SCOPE.
 *        eg
 *           in scope sheet2 we have a name that refers
 *           to sheet1.  That will remain!
 **/
void
gnm_named_expr_collection_unref (GnmNamedExprCollection *names)
{
	if (names != NULL && names->ref_count-- < 2) {
		g_hash_table_destroy (names->names);
		g_free (names);
	}
}

static GnmNamedExprCollection *
gnm_named_expr_collection_ref (GnmNamedExprCollection *names)
{
	names->ref_count++;
	return names;
}

/**
 * gnm_named_expr_collection_dump:
 * @names: (nullable): #GnmNamedExprCollection
 * @id: label used in the output
 *
 * Prints the contents of @names to stderr for debugging.
 **/
void
gnm_named_expr_collection_dump (GnmNamedExprCollection *names, const char *id)
{
	g_printerr ("Named collection %s\n", id);
	if (!names) {
		g_printerr ("  Empty\n");
		return;
	}

	if (names->names && g_hash_table_size (names->names)) {
		GHashTableIter hiter;
		gpointer key, value;

		g_printerr ("  Defined names:\n");
		g_hash_table_iter_init (&hiter, names->names);
		while (g_hash_table_iter_next (&hiter, &key, &value)) {
			const GOString *name = key;
			GnmNamedExpr const *nexpr = value;
			g_printerr ("    [%s] =>\n", name->str);
			if (name != nexpr->name)
				g_printerr ("      Weird keys: %p vs %p\n",
					    name, nexpr->name);
		}
	}
}

/**
 * gnm_named_expr_collection_sanity_check:
 * @names: #GnmNamedExprCollection
 * @id: label used in the output
 *
 * Checks that every key in @names points to a named expression with the
 * same name and reports any inconsistency to stderr.
 *
 * Returns: %TRUE if an inconsistency was found.
 **/
gboolean
gnm_named_expr_collection_sanity_check (GnmNamedExprCollection *names,
					const char *id)
{
	gboolean err = FALSE;
	g_printerr ("Checking sanity for container %s\n", id);
	if (names->names) {
		GHashTableIter hiter;
		gpointer key, value;

		g_hash_table_iter_init (&hiter, names->names);
		while (g_hash_table_iter_next (&hiter, &key, &value)) {
			const GOString *name = key;
			GnmNamedExpr const *nexpr = value;
			if (name != nexpr->name) {
				err = TRUE;
				g_printerr ("Container %s has strange defined name\n",
					    id);
				g_printerr ("  key is %p [%s]\n",
					    name, name->str);
				g_printerr ("  target's name is %p [%s]\n",
					    nexpr->name, nexpr->name->str);
			}
		}
	}
	return err;
}

GType
gnm_named_expr_collection_get_type (void)
{
	static GType t = 0;

	if (t == 0) {
		t = g_boxed_type_register_static ("GnmNamedExprCollection",
			 (GBoxedCopyFunc)gnm_named_expr_collection_ref,
			 (GBoxedFreeFunc)gnm_named_expr_collection_unref);
	}
	return t;
}

static void
cb_unlink_all_names (G_GNUC_UNUSED gpointer key,
		     gpointer value,
		     G_GNUC_UNUSED gpointer user_data)
{
	GnmNamedExpr *nexpr = value;
	GSList *deps = expr_name_unlink_deps (nexpr);
	g_slist_free (deps);
}

/**
 * gnm_named_expr_collection_unlink:
 * @names: (nullable): #GnmNamedExprCollection
 *
 * Unlinks the dependents of all names in @names.
 **/
void
gnm_named_expr_collection_unlink (GnmNamedExprCollection *names)
{
	if (!names)
		return;

	g_hash_table_foreach (names->names,
			      cb_unlink_all_names,
			      NULL);
}

static void
cb_relink_all_names (G_GNUC_UNUSED gpointer key,
		     gpointer value,
		     G_GNUC_UNUSED gpointer user_data)
{
	GnmNamedExpr *nexpr = value;
	expr_name_relink_deps (nexpr);
}

/**
 * gnm_named_expr_collection_relink:
 * @names: (nullable): #GnmNamedExprCollection
 *
 * Relinks the dependents of all names in @names.
 **/
void
gnm_named_expr_collection_relink (GnmNamedExprCollection *names)
{
	if (!names)
		return;

	g_hash_table_foreach (names->names,
			      cb_relink_all_names,
			      NULL);
}

/**
 * gnm_named_expr_collection_lookup:
 * @scope: (nullable): #GnmNamedExprCollection to search
 * @name: the name to look for
 *
 * Returns: (transfer none) (nullable): the named expression called @name
 * in @scope, or %NULL if @scope is %NULL or the name is not defined.
 **/
GnmNamedExpr *
gnm_named_expr_collection_lookup (GnmNamedExprCollection const *scope,
				  char const *name)
{
	if (scope != NULL) {
		GOString fake_name;

		fake_name.str = name;
		return g_hash_table_lookup (scope->names, &fake_name);
	} else
		return NULL;
}

static void
cb_list_names (G_GNUC_UNUSED gpointer key,
	       gpointer value,
	       gpointer user_data)
{
	GSList **pres = user_data;
	GO_SLIST_PREPEND (*pres, value);
}

/**
 * gnm_named_expr_collection_list:
 * @scope: (nullable): #GnmNamedExprCollection
 *
 * Returns: (element-type GnmNamedExpr) (transfer container):
 **/
GSList *
gnm_named_expr_collection_list (GnmNamedExprCollection const *scope)
{
	GSList *res = NULL;
	if (scope) {
		g_hash_table_foreach (scope->names,
				      cb_list_names,
				      &res);
	}
	return res;
}

static void
gnm_named_expr_collection_insert (GnmNamedExprCollection *scope,
				  GnmNamedExpr *nexpr)
{
	if (gnm_debug_flag ("names")) {
		char *scope_name = nexpr->pos.sheet
			? g_strdup_printf ("sheet %s", nexpr->pos.sheet->name_quoted)
			: g_strdup ("workbook");
		g_printerr ("Inserting name %s into its %s container\n",
			    nexpr->name->str,
			    scope_name);
		g_free (scope_name);
	}

	/* name can be active at this point, eg we are converting a
	 * placeholder, or changing a scope */
	nexpr->scope = scope;
	g_hash_table_replace (scope->names, (gpointer)nexpr->name, nexpr);
}

typedef struct {
	Sheet const *sheet;
	GnmRange const *r;
	GnmNamedExpr *res;
} CheckName;

static void
cb_check_name (G_GNUC_UNUSED gpointer key, GnmNamedExpr *nexpr,
	       CheckName *user)
{
	GnmValue *v;

	if (nexpr->scope == NULL || nexpr->is_hidden || !nexpr->texpr)
		return;

	v = gnm_expr_top_get_range (nexpr->texpr);
	if (v != NULL) {
		if (VALUE_IS_CELLRANGE (v)) {
			GnmRangeRef const *ref = &v->v_range.cell;
			if (!ref->a.col_relative &&
			    !ref->b.col_relative &&
			    !ref->a.row_relative &&
			    !ref->b.row_relative &&
			    eval_sheet (ref->a.sheet, user->sheet) == user->sheet &&
			    eval_sheet (ref->b.sheet, user->sheet) == user->sheet &&
			    MIN (ref->a.col, ref->b.col) == user->r->start.col &&
			    MAX (ref->a.col, ref->b.col) == user->r->end.col &&
			    MIN (ref->a.row, ref->b.row) == user->r->start.row &&
			    MAX (ref->a.row, ref->b.row) == user->r->end.row)
				user->res = nexpr;
		}
		value_release (v);
	}
}

static GnmNamedExpr *
gnm_named_expr_collection_check (GnmNamedExprCollection *scope,
				 Sheet const *sheet, GnmRange const *r)
{
	CheckName user;

	if (scope == NULL)
		return NULL;

	user.sheet = sheet;
	user.r	   = r;
	user.res   = NULL;

	g_hash_table_foreach (scope->names, (GHFunc)cb_check_name, &user);
	return user.res;
}

/**
 * gnm_named_expr_collection_foreach:
 * @names: #GnmNamedExprCollection
 * @func: (scope call): callback invoked for each name in the collection
 * @data: user data.
 *
 * Iterate over all names, including placeholders.
 **/
void
gnm_named_expr_collection_foreach (GnmNamedExprCollection *names,
				   GHFunc func,
				   gpointer data)
{
	g_hash_table_foreach (names->names, func, data);
}

/******************************************************************************/

/**
 * expr_name_handle_references:
 * @nexpr: #GnmNamedExpr
 * @add: %TRUE to register the references, %FALSE to unregister them
 *
 * Register or unregister a name with
 * all of the sheets it explicitly references.  This is necessary
 * because names are not dependents, and if they reference a deleted
 * sheet we will not notice.
 */
static void
expr_name_handle_references (GnmNamedExpr *nexpr, gboolean add)
{
	GSList *sheets, *ptr;

	sheets = gnm_expr_top_referenced_sheets (nexpr->texpr);

	for (ptr = sheets ; ptr != NULL ; ptr = ptr->next) {
		Sheet const *sheet = ptr->data;
		GnmNamedExpr *found;

		/* Implicit reference.  */
		if (!sheet)
			continue;

		/* No need to do anything during destruction */
		if (sheet->deps == NULL)
			continue;

		found = g_hash_table_lookup (sheet->deps->referencing_names, nexpr);
		if (add) {
			if (found == NULL)  {
				g_hash_table_insert (sheet->deps->referencing_names, nexpr, nexpr);
			} else {
				g_warning ("Name being registered multiple times ?");
			}
		} else {
			if (found == NULL)  {
				g_warning ("Unregistered name being removed?");
			} else {
				g_hash_table_remove (sheet->deps->referencing_names, nexpr);
			}
		}
	}
	g_slist_free (sheets);
}


/**
 * expr_name_lookup:
 * @pos: (nullable): #GnmParsePos identifying a #Sheet or a #Workbook.
 * @name: name of #GnmNamedExpr to look up.
 *
 * Returns: (transfer none) (nullable): #GnmNamedExpr named @name in the scope
 * given by @pos; %NULL if no such #GnmNamedExpr exists.
 */
GnmNamedExpr *
expr_name_lookup (GnmParsePos const *pp, char const *name)
{
	GnmNamedExpr *res = NULL;
	Sheet const *sheet = NULL;
	Workbook const *wb = NULL;

	g_return_val_if_fail (name != NULL, NULL);

	if (pp != NULL) {
		sheet = pp->sheet;
		wb = (sheet != NULL) ? sheet->workbook : pp->wb;
	}

	if (sheet != NULL && sheet->names != NULL)
		res = gnm_named_expr_collection_lookup (sheet->names, name);
	if (res == NULL && wb != NULL) {
		GnmNamedExprCollection *wnames = workbook_get_names (wb);
		if (wnames != NULL)
			res = gnm_named_expr_collection_lookup (wnames, name);
	}
	return res;
}


/**
 * expr_name_new:
 * @name: name for the new #GnmNamedExpr
 *
 * Creates a new name without linking it into any container.
 *
 * Returns: (transfer full): the newly created #GnmNamedExpr.
 **/
GnmNamedExpr *
expr_name_new (char const *name)
{
	GnmNamedExpr *nexpr;

	g_return_val_if_fail (name != NULL, NULL);

	nexpr = g_new0 (GnmNamedExpr,1);

	nexpr->ref_count	= 1;
	nexpr->name		= go_string_new (name);
	nexpr->texpr		= NULL;
	nexpr->dependents	= NULL;
	nexpr->is_hidden	= FALSE;
	nexpr->is_permanent	= FALSE;
	nexpr->is_editable	= TRUE;
	nexpr->scope = NULL;

	if (gnm_debug_flag ("names"))
		g_printerr ("Created new name %s\n", name);

	return nexpr;
}

struct cb_name_loop_check {
	/* One of these */
	char const *name;
	GnmNamedExpr *nexpr;

	gboolean res;
};

static GnmExpr const *
cb_name_loop_check (GnmExpr const *expr, GnmExprWalk *data)
{
	struct cb_name_loop_check *args = data->user;
	GnmNamedExpr const *nexpr2 = gnm_expr_get_name (expr);

	if (nexpr2 != NULL &&
	    ((args->name != NULL &&
	      strcmp (expr_name_name (nexpr2), args->name) == 0) ||
	     args->nexpr == nexpr2)) {
		args->res = TRUE;
		data->stop = TRUE;
	}

	return NULL;
}

/*
 * Returns TRUE if the tentative expression @texpr for @nexpr (if
 * non-NULL) or for the name @name (if non-NULL) would be circular.
 * The deep walk expands names at most once, so this is safe even if a
 * circular reference is already present.
 */
static gboolean
expr_name_check_loop (char const *name, GnmNamedExpr *nexpr,
		      GnmExprTop const *texpr)
{
	struct cb_name_loop_check args;

	g_return_val_if_fail (texpr != NULL, TRUE);

	args.name = name;
	args.nexpr = nexpr;
	args.res = FALSE;

	gnm_expr_walk_deep (texpr->expr, cb_name_loop_check, &args);

	return args.res;
}

/**
 * expr_name_check_for_loop:
 * @name: tentative name
 * @texpr: tentative expression
 *
 * Returns: %TRUE if defining the tentative name would cause a circular
 * name reference.
 */
gboolean
expr_name_check_for_loop (char const *name, GnmExprTop const *texpr)
{
	return expr_name_check_loop (name, NULL, texpr);
}

static void
expr_name_queue_deps (GnmNamedExpr *nexpr)
{
	if (nexpr->dependents)
		g_hash_table_foreach (nexpr->dependents,
				      (GHFunc)dependent_queue_recalc,
				      NULL);
}

/**
 * expr_name_add_unlinked:
 * @pp: parse position
 * @name: the name to be created
 * @texpr: (transfer full) (nullable): if texpr is %NULL then create a placeholder with value #NAME?
 * @error_msg: (out) (optional) (nullable): return location for an error
 *   message, or %NULL
 * @stub: (transfer none) (nullable): existing placeholder to reuse
 *
 * Adds a new defined name without linking it to any container.
 *
 * Returns: (transfer full) (nullable): the newly defined name.
 **/
GnmNamedExpr *
expr_name_add_unlinked (GnmParsePos const *pp, char const *name,
			GnmExprTop const *texpr, char **error_msg,
			GnmNamedExpr *stub)
{
	GnmNamedExpr *nexpr = NULL;
	GnmNamedExprCollection *scope = NULL;
	GOString fake_name;

	g_return_val_if_fail (pp != NULL, NULL);
	g_return_val_if_fail (pp->sheet != NULL || pp->wb != NULL, NULL);
	g_return_val_if_fail (name != NULL, NULL);
	g_return_val_if_fail (stub == NULL || expr_name_is_placeholder (stub), NULL);

	if (error_msg)
		*error_msg = NULL;

	fake_name.str = name;

	if (gnm_debug_flag ("names")) {
		char *str = gnm_expr_top_as_string (texpr, pp, NULL);
		g_printerr ("Adding Name=[%s] texpr=[%s] stub=[%s]\n",
			    name, str, stub ? expr_name_name (stub) : "-");
		g_free (str);
	}

	if (texpr != NULL &&
	    (expr_name_check_for_loop (name, texpr) ||
	     (stub && expr_name_check_for_loop (expr_name_name (stub), texpr)))) {
		gnm_expr_top_unref (texpr);
		if (error_msg)
			*error_msg = g_strdup_printf (_("'%s' has a circular reference"), name);
		return NULL;
	}

	scope = (pp->sheet != NULL) ? pp->sheet->names : workbook_get_names (pp->wb);

	nexpr = g_hash_table_lookup (scope->names, &fake_name);
	if (nexpr == NULL) {
		if (stub != NULL) {
			nexpr = expr_name_ref (stub);
		} else {
			nexpr = expr_name_new (name);
		}
	} else {
		if (nexpr->is_permanent) {
			/* If this is a permanent name, we may be adding it */
			/* on opening of a file, although */
			/* the name is already in place. */
			expr_name_ref (nexpr);
		} else if (scope == nexpr->scope && expr_name_is_placeholder (nexpr)) {
			expr_name_ref (nexpr);
		} else {
			if (error_msg != NULL)
				*error_msg = (pp->sheet != NULL)
					? g_strdup_printf (_("'%s' is already defined in sheet"), name)
					: g_strdup_printf (_("'%s' is already defined in workbook"), name);

			gnm_expr_top_unref (texpr);
			return NULL;
		}
	}

	parse_pos_init (&nexpr->pos,
		pp->wb, pp->sheet, pp->eval.col, pp->eval.row);
	if (texpr == NULL)
		texpr = gnm_expr_top_new_constant
			(value_new_error_NAME (NULL));
	expr_name_set_expr (nexpr, texpr);
	if (stub && !g_str_equal (name, nexpr->name->str))
		expr_name_set_name (nexpr, name);

	return nexpr;
}

/**
 * expr_name_add:
 * @pp: parse position
 * @name: the name to be created
 * @texpr: (transfer full) (nullable): if texpr is %NULL then create a placeholder with value #NAME?
 * @error_msg: (out) (optional) (nullable): return location for an error
 *   message, or %NULL
 * @stub: (transfer none) (nullable): existing placeholder to reuse
 *
 * Adds a new defined name and link it to the container.
 *
 * Returns: (transfer none) (nullable): the newly defined name.
 **/
GnmNamedExpr *
expr_name_add (GnmParsePos const *pp, char const *name,
	       GnmExprTop const *texpr, char **error_msg,
	       GnmNamedExpr *stub)
{
	GnmNamedExpr *nexpr = expr_name_add_unlinked (pp, name, texpr, error_msg, stub);

	if (nexpr) {
		GnmNamedExprCollection *scope = pp->sheet ? pp->sheet->names : workbook_get_names (pp->wb);

		if (nexpr->scope == scope) {
			expr_name_unref (nexpr);
		} else {
			g_assert (nexpr->scope == NULL);
			gnm_named_expr_collection_insert (scope, nexpr);
		}
	}

	return nexpr;
}


/**
 * expr_name_ref:
 * @nexpr: #GnmNamedExpr
 *
 * Increments the reference count of @nexpr.
 *
 * Returns: (transfer full): @nexpr itself.
 **/
GnmNamedExpr *
expr_name_ref (GnmNamedExpr *nexpr)
{
	g_return_val_if_fail (nexpr != NULL, NULL);
	// g_printerr ("%s: %p.ref_count %d -> %d\n", __func__, nexpr, nexpr->ref_count, nexpr->ref_count + 1);
	nexpr->ref_count++;
	return nexpr;
}

/**
 * expr_name_unref:
 * @nexpr: (transfer full): #GnmNamedExpr
 *
 * Decrements the reference count of @nexpr and frees it when the count
 * reaches zero.  @nexpr must not be linked into a container at that point.
 **/
void
expr_name_unref (GnmNamedExpr *nexpr)
{
	g_return_if_fail (nexpr != NULL);

	// g_printerr ("%s: %p.ref_count %d -> %d\n", __func__, nexpr, nexpr->ref_count, nexpr->ref_count - 1);
	// if ((unsigned)(nexpr->ref_count) > 1000) abort ();

	if (nexpr->ref_count-- > 1)
		return;

	if (gnm_debug_flag ("names"))
		g_printerr ("Finalizing name %s\n", nexpr->name->str);

	g_return_if_fail (nexpr->scope == NULL);

	go_string_unref (nexpr->name);
	nexpr->name = NULL;

	if (nexpr->texpr != NULL)
		expr_name_set_expr (nexpr, NULL);

	if (nexpr->dependents != NULL) {
		g_hash_table_destroy (nexpr->dependents);
		nexpr->dependents  = NULL;
	}

	nexpr->pos.wb      = NULL;
	nexpr->pos.sheet   = NULL;

	g_free (nexpr);
}

GType
gnm_named_expr_get_type (void)
{
	static GType t = 0;

	if (t == 0) {
		t = g_boxed_type_register_static ("GnmNamedExpr",
			 (GBoxedCopyFunc)expr_name_ref,
			 (GBoxedFreeFunc)expr_name_unref);
	}
	return t;
}

/**
 * expr_name_remove:
 * @nexpr: #GnmNamedExpr to remove
 *
 * Remove a @nexpr from its container and deactivate it.
 * NOTE : @nexpr may continue to exist if things still have references to it,
 * but they will evaluate to #REF!
 **/
void
expr_name_remove (GnmNamedExpr *nexpr)
{
	g_return_if_fail (nexpr != NULL);
	g_return_if_fail (nexpr->scope != NULL);

	if (gnm_debug_flag ("names")) {
		g_printerr ("Removing name %s from its container\n",
			    nexpr->name->str);
	}

	g_hash_table_remove (nexpr->scope->names, nexpr->name);
}

/**
 * expr_name_name:
 * @nexpr: #GnmNamedExpr
 *
 * Returns: (transfer none): the name of @nexpr.
 **/
const char *
expr_name_name (GnmNamedExpr const *nexpr)
{
	g_return_val_if_fail (nexpr != NULL, NULL);
	return nexpr->name->str;
}

/**
 * expr_name_set_name:
 * @nexpr: the named expression
 * @new_name: the new name of the expression
 *
 * Returns: %TRUE on error.
 */
gboolean
expr_name_set_name (GnmNamedExpr *nexpr,
		    const char *new_name)
{
	const char *old_name;
	GHashTable *h;
	GOString fake_new_name;

	g_return_val_if_fail (nexpr != NULL, TRUE);
	g_return_val_if_fail (nexpr->scope == NULL || new_name, TRUE);

	old_name = nexpr->name->str;
	if (go_str_compare (new_name, old_name) == 0)
		return FALSE;

	fake_new_name.str = new_name;
	if (gnm_debug_flag ("names"))
		g_printerr ("Renaming name %s to %s\n", old_name, new_name);
	h = nexpr->scope ? nexpr->scope->names : NULL;
	if (h) {
		if (new_name &&
		    (g_hash_table_lookup (nexpr->scope->names,
					  &fake_new_name))) {
			/* The only error not to be blamed on the programmer is
			   already-in-use.  */
			return TRUE;
		}

		g_hash_table_steal (h, nexpr->name);
		// We now own a ref
	}

	go_string_unref (nexpr->name);
	nexpr->name = go_string_new (new_name);

	if (h) {
		g_hash_table_insert (h, (gpointer)nexpr->name, nexpr);
		// We just gave away a ref
	}

	return FALSE;
}


/**
 * expr_name_as_string:
 * @nexpr: A #GnmNamedExpr
 * @pp: (nullable): Position where name was defined.
 * @fmt: #GnmConventions describing how to render @nexpr
 *
 * Returns: (transfer full): The rendering of @nexpr given convention @fmt.
 */
char *
expr_name_as_string (GnmNamedExpr const *nexpr, GnmParsePos const *pp,
		     GnmConventions const *fmt)
{
	if (pp == NULL)
		pp = &nexpr->pos;
	return gnm_expr_top_as_string (nexpr->texpr, pp, fmt);
}

/**
 * expr_name_eval:
 * @nexpr: (nullable): A #GnmNamedExpr
 * @pos: Position where evaluation takes place
 * @flags: #GnmExprEvalFlags flags describing context.
 *
 * Returns: (transfer full): The resulting value.
 */
GnmValue *
expr_name_eval (GnmNamedExpr const *nexpr, GnmEvalPos const *pos,
		GnmExprEvalFlags flags)
{
	g_return_val_if_fail (pos, NULL);

	if (!nexpr)
		return value_new_error_NAME (pos);

	return gnm_expr_top_eval (nexpr->texpr, pos, flags);
}

/**
 * expr_name_downgrade_to_placeholder:
 * @nexpr: #GnmNamedExpr to convert to a placeholder
 *
 * Takes a real non-placeholder name and converts it to being a placeholder.
 * unrefing its expression
 **/
void
expr_name_downgrade_to_placeholder (GnmNamedExpr *nexpr)
{
	g_return_if_fail (nexpr != NULL);

	expr_name_set_expr
		(nexpr,
		 gnm_expr_top_new_constant (value_new_error_NAME (NULL)));
}

/*******************************************************************
 * Manage things that depend on named expressions.
 */
/**
 * expr_name_set_pos:
 * @nexpr: the named expression
 * @pp: the new position
 * @why: (out) (optional) (nullable): a translated error string in
 *       case of errors.
 *
 * Returns: %TRUE in case of error.
 **/
gboolean
expr_name_set_pos (GnmNamedExpr *nexpr, GnmParsePos const *pp, char **why)
{
	GnmNamedExprCollection *old_scope, *new_scope;

	if (why)
		*why = NULL;

	g_return_val_if_fail (nexpr != NULL, TRUE);
	g_return_val_if_fail (pp != NULL, TRUE);

	old_scope = nexpr->scope;
	new_scope = pp->sheet ? pp->sheet->names : workbook_get_names (pp->wb);

	if (old_scope != new_scope &&
	    (g_hash_table_lookup (new_scope->names, nexpr->name))) {
		if (why) {
			const char *fmt = pp->sheet
				? _("'%s' is already defined in sheet")
				: _("'%s' is already defined in workbook");
			*why = g_strdup_printf (fmt, nexpr->name->str);
		}
		return TRUE;
	}

	if (old_scope)
		g_hash_table_steal (old_scope->names, nexpr->name);

	nexpr->pos = *pp;
	gnm_named_expr_collection_insert (new_scope, nexpr);

	return FALSE;
}

/**
 * expr_name_set_expr:
 * @nexpr: #GnmNamedExpr to change
 * @texpr: (transfer full) (nullable): the new contents
 *
 * Set the content of @nexpr to @texpr.  A definition that would make
 * @nexpr refer to itself, directly or indirectly, is replaced by a
 * broken reference.
 **/
void
expr_name_set_expr (GnmNamedExpr *nexpr, GnmExprTop const *texpr)
{
	GSList *good = NULL;

	g_return_if_fail (nexpr != NULL);

	if (texpr == nexpr->texpr) {
		gnm_expr_top_unref (texpr);
		return;
	}

	if (texpr != NULL && expr_name_check_loop (NULL, nexpr, texpr)) {
		/*
		 * Refuse to create a circular definition.  Nobody should
		 * get here since callers normally check first, but this
		 * is the choke point.
		 */
		if (gnm_debug_flag ("names"))
			g_printerr ("Refusing circular definition of %s\n",
				    expr_name_name (nexpr));
		gnm_expr_top_unref (texpr);
		texpr = gnm_expr_top_new_constant
			(value_new_error_REF (NULL));
	}

	if (nexpr->texpr != NULL) {
		GSList *deps = NULL, *junk = NULL;

		deps = expr_name_unlink_deps (nexpr);
		expr_name_handle_references (nexpr, FALSE);
		gnm_expr_top_unref (nexpr->texpr);

		/*
		 * We do not want to relink deps for sheets that are going
		 * away.  This speeds up exit for workbooks with lots of
		 * names defined.
		 */
		while (deps) {
			GSList *next = deps->next;
			GnmDependent const *dep = deps->data;

			if (dep->sheet && dep->sheet->being_invalidated)
				deps->next = junk, junk = deps;
			else
				deps->next = good, good = deps;

			deps = next;
		}

		g_slist_free (junk);
	}
	nexpr->texpr = texpr;
	dependents_link (good);
	g_slist_free (good);

	if (texpr != NULL)
		expr_name_handle_references (nexpr, TRUE);

	expr_name_queue_deps (nexpr);
}

/**
 * expr_name_add_dep:
 * @nexpr: #GnmNamedExpr
 * @dep: #GnmDependent that depends on @nexpr
 *
 * Records @dep as a dependent of @nexpr.
 **/
void
expr_name_add_dep (GnmNamedExpr *nexpr, GnmDependent *dep)
{
	if (nexpr->dependents == NULL)
		nexpr->dependents = g_hash_table_new (g_direct_hash,
						      g_direct_equal);

	g_hash_table_insert (nexpr->dependents, dep, dep);
}

/**
 * expr_name_remove_dep:
 * @nexpr: #GnmNamedExpr
 * @dep: #GnmDependent to remove
 *
 * Removes @dep from the dependents of @nexpr.
 **/
void
expr_name_remove_dep (GnmNamedExpr *nexpr, GnmDependent *dep)
{
	g_return_if_fail (nexpr->dependents != NULL);

	g_hash_table_remove (nexpr->dependents, dep);
}

/**
 * expr_name_is_placeholder:
 * @ne: #GnmNamedExpr to check
 *
 * Returns: %TRUE if @ne is a placeholder for an unknown name
 **/
gboolean
expr_name_is_placeholder (GnmNamedExpr const *nexpr)
{
	g_return_val_if_fail (nexpr != NULL, FALSE);

	return (nexpr->texpr == NULL ||
		gnm_expr_top_is_err (nexpr->texpr, GNM_ERROR_NAME));
}

/**
 * expr_name_is_active:
 * @nexpr: #GnmNamedExpr
 *
 * Returns: %TRUE if @nexpr is linked into a container.
 **/
gboolean
expr_name_is_active (GnmNamedExpr const *nexpr)
{
	g_return_val_if_fail (nexpr != NULL, FALSE);
	return nexpr->scope != NULL;
}

struct cb_expr_name_in_use {
	GnmNamedExpr *nexpr;
	gboolean in_use;
};

static void
cb_expr_name_in_use (G_GNUC_UNUSED gconstpointer key,
		     GnmNamedExpr *nexpr,
		     struct cb_expr_name_in_use *pdata)
{
	if (!pdata->in_use && nexpr->texpr != NULL) {
		struct cb_name_loop_check args;

		args.name = NULL;
		args.nexpr = pdata->nexpr;
		args.res = FALSE;
		gnm_expr_walk (nexpr->texpr->expr, cb_name_loop_check, &args);
		pdata->in_use = args.res;
	}
}

/**
 * expr_name_in_use:
 * @nexpr: A named expression.
 *
 * Returns: %TRUE, if the named expression appears to be in use.  This is an
 * approximation only, as we only look at the workbook in which the name is
 * defined.
 */

gboolean
expr_name_in_use (GnmNamedExpr *nexpr)
{
	Workbook *wb;
	struct cb_expr_name_in_use data;

	if (nexpr->dependents != NULL &&
	    g_hash_table_size (nexpr->dependents) != 0)
		return TRUE;

	data.nexpr = nexpr;
	data.in_use = FALSE;

	wb = nexpr->pos.sheet ? nexpr->pos.sheet->workbook : nexpr->pos.wb;
	workbook_foreach_name (wb, FALSE,
			       (GHFunc)cb_expr_name_in_use,
			       &data);

	return data.in_use;
}


/**
 * expr_name_cmp_by_name:
 * @a: first #GnmNamedExpr
 * @b: second #GnmNamedExpr
 *
 * Compares @a and @b by scope and then by name; suitable for use as a
 * #GCompareFunc when sorting named expressions.
 *
 * Returns: a negative value, zero, or a positive value if @a sorts before,
 * the same as, or after @b, respectively.
 **/
int
expr_name_cmp_by_name (GnmNamedExpr const *a, GnmNamedExpr const *b)
{
	Sheet const *sheeta = a->pos.sheet;
	Sheet const *sheetb = b->pos.sheet;
	int res = 0;

	if (sheeta != sheetb) {
		/* Locals after non-locals.  */
		if (!sheeta || !sheetb)
			return (!sheeta) - (!sheetb);

		/* By non-local sheet order.  */
		res = g_utf8_collate (sheeta->name_case_insensitive,
				      sheetb->name_case_insensitive);
	}

	if (res == 0)	/* By name.  */
		res = go_utf8_collate_casefold (a->name->str, b->name->str);

	return res;
}

/**
 * sheet_names_check:
 * @sheet: #Sheet
 * @r: #GnmRange
 *
 * Returns: (transfer none) (nullable): The name of a #GnmNamedExpr if
 * @sheet!@r is the target of a named range.
 *
 * Preference is given to workbook scope over sheet.
 **/
char const *
sheet_names_check (Sheet const *sheet, GnmRange const *r)
{
	GnmNamedExpr *nexpr;
	GnmRange tmp;

	g_return_val_if_fail (IS_SHEET (sheet), NULL);
	g_return_val_if_fail (r != NULL, NULL);

	tmp = *r;
	range_normalize (&tmp);
	nexpr = gnm_named_expr_collection_check (sheet->names, sheet, &tmp);
	if (nexpr == NULL) {
		nexpr = gnm_named_expr_collection_check (workbook_get_names (sheet->workbook), sheet, &tmp);
		/* The global name is not accessible if there is a local name (#306685) */
		if (nexpr != NULL &&
		    gnm_named_expr_collection_lookup (sheet->names, nexpr->name->str) != NULL)
			return NULL;
	}

	return (nexpr != NULL) ? nexpr->name->str : NULL;
}


/**
 * expr_name_perm_add:
 * @sheet: #Sheet
 * @name: name
 * @texpr: (transfer full): value of the name
 * @is_editable: whether this is a predefined action
 *
 * This is a wrapper around expr_name_add to set this as permanent name.
 **/
void
expr_name_perm_add (Sheet *sheet, char const *name,
		    GnmExprTop const *value,
		    gboolean is_editable)
{
	GnmNamedExpr *res;
	GnmParsePos pp;

	parse_pos_init_sheet (&pp, sheet);
	res = expr_name_add (&pp, name, value, NULL, NULL);
	if (res) {
		res->is_permanent = TRUE;
		res->is_editable = is_editable;
	}
}

/* ------------------------------------------------------------------------- */

static void
expr_name_set_expr_ref (GnmNamedExpr *nexpr, GnmExprTop const *texpr)
{
	gnm_expr_top_ref (texpr);
	expr_name_set_expr (nexpr, texpr);
}

/**
 * expr_name_set_expr_undo_new:
 * @nexpr: #GnmNamedExpr
 *
 * Returns: (transfer full):
 **/
GOUndo *
expr_name_set_expr_undo_new (GnmNamedExpr *ne)
{
	expr_name_ref (ne);
	gnm_expr_top_ref (ne->texpr);

	return go_undo_binary_new (ne, (gpointer)ne->texpr,
				   (GOUndoBinaryFunc)expr_name_set_expr_ref,
				   (GFreeFunc)expr_name_unref,
				   (GFreeFunc)gnm_expr_top_unref);
}

/* ------------------------------------------------------------------------- */
