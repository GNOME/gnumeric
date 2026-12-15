#include <gnumeric-config.h>
#include <gnumeric.h>
#include <gnumeric-simple-canvas.h>

#include <sheet-control-gui-priv.h>
#include <gutils.h>
#include <goffice/goffice.h>
#include <gsf/gsf-impl-utils.h>

static gboolean debug_canvas_grab;

static GtkWidgetClass const *parent;
static gboolean
gnm_simple_canvas_key_press (GtkWidget *widget, GdkEventKey *event)
{
	GnmSimpleCanvas *gcanvas = GNM_SIMPLE_CANVAS (widget);

	if (gcanvas->scg->grab_stack > 0)
		return TRUE;
	return parent->key_press_event (widget, event);
}

static gboolean
gnm_simple_canvas_key_release (GtkWidget *widget, GdkEventKey *event)
{
	GnmSimpleCanvas *gcanvas = GNM_SIMPLE_CANVAS (widget);

	if (gcanvas->scg->grab_stack > 0)
		return TRUE;
	return parent->key_release_event (widget, event);
}

static void
gnm_simple_canvas_class_init (GtkWidgetClass *klass)
{
	parent = g_type_class_peek_parent (klass);
	klass->key_press_event	 = gnm_simple_canvas_key_press;
	klass->key_release_event = gnm_simple_canvas_key_release;
	debug_canvas_grab = gnm_debug_flag ("canvas-grab");
}

/**
 * gnm_simple_canvas_get_type:
 *
 * Returns: the #GType for #GnmSimpleCanvas.
 **/
GSF_CLASS (GnmSimpleCanvas, gnm_simple_canvas,
	   gnm_simple_canvas_class_init, NULL,
	   GOC_TYPE_CANVAS)

/**
 * gnm_simple_canvas_new:
 * @scg: #SheetControlGUI
 *
 * Returns: (transfer floating): a new #GocCanvas.
 **/
GocCanvas *
gnm_simple_canvas_new (SheetControlGUI *scg)
{
	GnmSimpleCanvas *gcanvas = g_object_new (GNM_SIMPLE_CANVAS_TYPE, NULL);
	gcanvas->scg  = scg;

	return GOC_CANVAS (gcanvas);
}

/**
 * gnm_simple_canvas_ungrab:
 * @item: #GocItem
 *
 * Releases a grab on the canvas.
 **/
void
gnm_simple_canvas_ungrab (GocItem *item)
{
	GnmSimpleCanvas *gcanvas = GNM_SIMPLE_CANVAS(item->canvas);

	g_return_if_fail (gcanvas != NULL);

	gcanvas->scg->grab_stack--;
	if (debug_canvas_grab)
		g_printerr ("Grab dec to %d\n", gcanvas->scg->grab_stack);
	goc_item_ungrab (item);
}

/**
 * gnm_simple_canvas_grab:
 * @item: #GocItem
 *
 * Grabs the canvas for @item.
 **/
void
gnm_simple_canvas_grab (GocItem *item)
{
	GnmSimpleCanvas *gcanvas = GNM_SIMPLE_CANVAS(item->canvas);

	g_return_if_fail (gcanvas != NULL);

	gcanvas->scg->grab_stack++;
	if (debug_canvas_grab)
		g_printerr ("Grab inc to %d\n", gcanvas->scg->grab_stack);
	goc_item_grab (item);
}
