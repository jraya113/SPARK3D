#include "actor_cut.hpp"

#include <gtest/gtest.h>

#include <vtkActor.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPlaneCollection.h>
#include <vtkPolyDataMapper.h>
#include <vtkShaderProperty.h>

#include <string>

TEST(ActorCutTest, CutsOnceAndAsksForTheSamePrecisionInBothShaders) {
    vtkNew<vtkActor> actor;
    vtkNew<vtkPolyDataMapper> mapper;
    actor->SetMapper(mapper);
    vtkNew<vtkPlane> plane;
    spark3d::viewport::CutActor(actor, plane);
    spark3d::viewport::CutActor(actor, plane);
    ASSERT_TRUE(mapper->GetClippingPlanes());
    EXPECT_EQ(mapper->GetClippingPlanes()->GetNumberOfItems(), 1);

    auto* shaders = actor->GetShaderProperty();
    ASSERT_EQ(shaders->GetNumberOfShaderReplacements(), 1);
    std::string name;
    std::string replacement;
    bool first = false;
    bool all = false;
    shaders->GetNthShaderReplacement(0, name, first, replacement, all);
    EXPECT_TRUE(first) << "It must come before VTK's own declarations.";
    EXPECT_NE(replacement.find("precision highp int;"), std::string::npos);

    spark3d::viewport::CutActor(actor, nullptr);
    EXPECT_TRUE(!mapper->GetClippingPlanes() || mapper->GetClippingPlanes()->GetNumberOfItems() == 0);
}

TEST(ActorCutTest, KeepsWhatIsOnTheRightSideOfEitherPlane) {
    vtkNew<vtkActor> actor;
    vtkNew<vtkPolyDataMapper> mapper;
    actor->SetMapper(mapper);
    vtkNew<vtkPlane> first;
    vtkNew<vtkPlane> second;
    auto* shaders = actor->GetShaderProperty();
    spark3d::viewport::CutActor(actor, {{first, second}, false});
    EXPECT_EQ(mapper->GetClippingPlanes()->GetNumberOfItems(), 2);
    const int before = shaders->GetNumberOfShaderReplacements();
    spark3d::viewport::CutActor(actor, {{first, second}, true});
    EXPECT_EQ(mapper->GetClippingPlanes()->GetNumberOfItems(), 2);
    EXPECT_EQ(shaders->GetNumberOfShaderReplacements(), before + 1);
    spark3d::viewport::CutActor(actor, {{first, second}, false});
    EXPECT_EQ(shaders->GetNumberOfShaderReplacements(), before);
}
