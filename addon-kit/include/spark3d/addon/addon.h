/* What an add-on for SPARK3D and SPARK3D itself say to each other. An add-on is a shared library that
 * SPARK3D loads into its own process, so a crash in it ends SPARK3D too.
 *
 * This is plain C, so that an add-on can come from another compiler, and keeps working with later versions of
 * SPARK3D. C++ code uses addon.hpp instead. All texts are UTF-8, and arguments and answers are JSON objects.
 *
 * SPARK3D calls the add-on only on the thread that its windows live on, and takes calls only from that thread. */
#ifndef SPARK3D_ADDON_ADDON_H
#define SPARK3D_ADDON_ADDON_H

#include <stddef.h>
#include <stdint.h>

/* The "api" of addon.json that belongs to this file */
#define SPARK3D_ADDON_API 2

#if defined(_WIN32)
#define SPARK3D_ADDON_EXPORT __declspec(dllexport)
#else
#define SPARK3D_ADDON_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Receives a text, which is gone when the function returns. So neither side frees the memory of the other. */
typedef void (*Spark3dTake)(void* to, const char* text, size_t size);

/* What SPARK3D offers. It stays valid until `stop` has returned. */
typedef struct Spark3dHost {
    uint32_t size; /* Of this struct. Later versions only add members at the end. */
    uint32_t api;
    void* context; /* The first argument of the functions below */

    /* Calls a function of SPARK3D, such as "model.list_bodies". `take` gets the answer when this returns 1, and the
     * reason in plain words when it returns 0. The manual lists the functions. */
    int (*call)(void* context, const char* function, const char* arguments, Spark3dTake take, void* to);

    /* Shows a QWidget in a panel beside the 3D view, and brings back one with the same `id` that was closed.
     * SPARK3D owns the widget from then on, and deletes it when `id` gets another one and before `stop`.
     * Returns 1, or 0 when addon.json does not say with which "qt" the add-on was built. */
    int (*showPanel)(void* context, const char* id, const char* title, void* widget);

    void* mainWindow; /* The QWidget that windows of the add-on belong to */
} Spark3dHost;

/* What the add-on fills in when it starts. Functions that it does not need stay 0. */
typedef struct Spark3dAddon {
    uint32_t size; /* Set by SPARK3D */
    void* self;    /* The first argument of the functions below */

    /* Runs a command of addon.json. `values` has the answers to its fields. Returns 1, or 0 after giving the reason to
     * `take`. All changes to the model are one undo step, and none of them stays when the command fails. */
    int (*run)(void* self, const char* command, const char* values, Spark3dTake take, void* to);

    /* The document or the selection is another one now: `what` is "document" or "selection". */
    void (*changed)(void* self, const char* what);

    /* The add-on was switched off, or SPARK3D closes. Windows and timers of the add-on have to end here. */
    void (*stop)(void* self);
} Spark3dAddon;

/* The one function that each add-on exports, with the name spark3d_addon_start. Returns 1, or 0 after giving the
 * reason to `take`. */
typedef int (*Spark3dAddonStart)(const Spark3dHost* host, Spark3dAddon* addon, Spark3dTake take, void* to);

#ifdef __cplusplus
}
#endif

#endif
