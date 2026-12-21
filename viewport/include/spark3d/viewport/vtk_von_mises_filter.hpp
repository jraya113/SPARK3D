#pragma once

#include <vtkPassInputTypeAlgorithm.h>

#include <string>

/// Multi-threaded VTK filter computing von Mises equivalent stress from a
/// 6-component symmetric Cauchy stress tensor array ("Stress": SXX, SYY, SZZ, SXY, SYZ, SZX)
/// using vtkSMPTools::For.
class vtkVonMisesStressFilter : public vtkPassInputTypeAlgorithm {
public:
    static vtkVonMisesStressFilter* New();
    vtkTypeMacro(vtkVonMisesStressFilter, vtkPassInputTypeAlgorithm);

    void SetStressArrayName(const std::string& name) { stressArrayName_ = name; Modified(); }
    [[nodiscard]] const std::string& GetStressArrayName() const noexcept { return stressArrayName_; }

    void SetOutputArrayName(const std::string& name) { outputArrayName_ = name; Modified(); }
    [[nodiscard]] const std::string& GetOutputArrayName() const noexcept { return outputArrayName_; }

protected:
    vtkVonMisesStressFilter() = default;
    ~vtkVonMisesStressFilter() override = default;

    int RequestData(
        vtkInformation* request,
        vtkInformationVector** inputVector,
        vtkInformationVector* outputVector) override;

private:
    vtkVonMisesStressFilter(const vtkVonMisesStressFilter&) = delete;
    void operator=(const vtkVonMisesStressFilter&) = delete;

    std::string stressArrayName_ = "Stress";
    std::string outputArrayName_ = "VonMisesStress";
};
