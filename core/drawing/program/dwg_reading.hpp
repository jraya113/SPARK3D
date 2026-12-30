#pragma once

/// Writes the lines and curves of a DWG file as a DXF file that `IoPipeline::ImportDxf` reads: the model space, and
/// the blocks that it needs. Of everything else only the kind is named, so that the reader can say what is left out.
/// Gives back what is wrong, or null.
[[nodiscard]] const char* WriteDwgAsDxf(const char* dwgFile, const char* dxfFile);
