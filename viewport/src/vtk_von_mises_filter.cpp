#include "spark3d/viewport/vtk_von_mises_filter.hpp"

#include <vtkDataArray.h>
#include <vtkDataSet.h>
#include <vtkDoubleArray.h>
#include <vtkInformation.h>
#include <vtkInformationVector.h>
#include <vtkNew.h>
#include <vtkObjectFactory.h>
#include <vtkPointData.h>
#include <vtkSMPTools.h>

#include <cmath>

vtkStandardNewMacro(vtkVonMisesStressFilter);

int vtkVonMisesStressFilter::RequestData(
    vtkInformation*,
    vtkInformationVector** inputVector,
    vtkInformationVector* outputVector) {
    vtkDataSet* input = vtkDataSet::GetData(inputVector[0], 0);
    vtkDataSet* output = vtkDataSet::GetData(outputVector, 0);
    if (!input || !output) {
        return 0;
    }

    output->ShallowCopy(input);
    vtkDataArray* stress = input->GetPointData()->GetArray(stressArrayName_.c_str());
    if (!stress || stress->GetNumberOfComponents() < 6) {
        return 1;
    }

    const vtkIdType numPts = stress->GetNumberOfTuples();
    vtkNew<vtkDoubleArray> vm;
    vm->SetName(outputArrayName_.c_str());
    vm->SetNumberOfComponents(1);
    vm->SetNumberOfTuples(numPts);

    double* outPtr = vm->GetPointer(0);

    // Multi-threaded computation via VTK SMP backend.
    vtkSMPTools::For(0, numPts, [stress, outPtr](vtkIdType begin, vtkIdType end) {
        for (vtkIdType i = begin; i < end; ++i) {
            double s[6]{};
            stress->GetTuple(i, s);
            const double dxx = s[0] - s[1];
            const double dyy = s[1] - s[2];
            const double dzz = s[2] - s[0];
            const double eq = std::sqrt(
                0.5 * (dxx * dxx + dyy * dyy + dzz * dzz +
                       6.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5])));
            outPtr[i] = eq;
        }
    });

    output->GetPointData()->AddArray(vm);
    output->GetPointData()->SetActiveScalars(outputArrayName_.c_str());
    return 1;
}
