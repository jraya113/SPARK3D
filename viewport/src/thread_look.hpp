#pragma once

#include "spark3d/document/noted_threads.hpp"

#include <vtkSmartPointer.h>

#include <functional>
#include <vector>

class TopoDS_Face;
class vtkActor;
class vtkIdTypeArray;
class vtkMapper;
class vtkPolyData;

namespace spark3d::viewport {

/// Threads that no solid has a groove for. The graphics card shades the round face as if the groove were there, so
/// they cost no triangles, stay sharp from close by, and fade into an even tone far away.

/// The name of the point values that say where each point lies in its thread: cosine and sine of its place around
/// the axis, counted from the end of the thread, and the turns that are left to that end. All 0 without a thread.
///
/// They are the texture coordinates of the mesh, which no body uses otherwise. VTK gives a shader values under a name
/// of their own (`MapDataArrayToVertexAttribute`) only on computers. On Android it hands on just the points, colors,
/// normals, tangents and texture coordinates, and anything else is silently 0.
inline constexpr const char* kThreadPlaces = "ThreadPlaces";

/// A copy of the mesh that knows its threads, or the mesh itself when none of them shows. `faceOf` gives a face by
/// its index and null for one that does not exist, `idOf` the number of its cells.
[[nodiscard]] vtkSmartPointer<vtkPolyData> WithThreads(vtkPolyData* mesh, const std::vector<document::NotedThread>& threads,
                                                       const std::function<TopoDS_Face(int)>& faceOf,
                                                       const std::function<long long(const TopoDS_Face&)>& idOf);

/// Whether the mapper shows a mesh with threads.
[[nodiscard]] bool HasThreads(vtkMapper* mapper);
/// Lets the actor draw the threads of its mesh, if there are any.
void ShadeThreads(vtkActor* actor);

} // namespace spark3d::viewport
