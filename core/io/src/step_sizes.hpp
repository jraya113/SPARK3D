#pragma once

#include "step_tolerance_details.hpp"

#include <vector>

// What AP242 and the rules of its users (CAx-IF) ask of sizes, and what Open CASCADE cannot write in that way.
namespace spark3d::io {

/// A size itself may only say that it is exact or a reference. So its other texts, such as "4X", become a text on its face,
/// which other programs show as text.
void TakeNotesOffSizes(StepFileText& file, const std::vector<WrittenAnnotation>& written);
/// The other way around, before Open CASCADE reads the file. Only for the texts that TakeNotesOffSizes has made.
void PutNotesOnSizes(StepFileText& file);

/// The numbers of angles are in degrees already, while Open CASCADE has given them the unit of the part, which is the radian.
void GiveAnglesDegrees(StepFileText& file);

/// The kind of each picture, in the words of the rules, such as "diameter dimension", and a name that no other one has.
void NamePictures(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written);

} // namespace spark3d::io
