#include "spark3d/io/io_pipeline.hpp"

#include "part_looks.hpp"
#include "step_annotations.hpp"
#include "step_completion.hpp"
#include "step_cycles.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/package/linked_file.hpp"
#include "spark3d/process/process_runner.hpp"

#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <IFSelect_ReturnStatus.hxx>
#include <IGESCAFControl_Reader.hxx>
#include <IGESCAFControl_Writer.hxx>
#include <IGESData_GlobalSection.hxx>
#include <IGESData_IGESModel.hxx>
#include <Interface_Static.hxx>
#include <NCollection_Sequence.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <STEPConstruct_ExternRefs.hxx>
#include <STEPControl_Controller.hxx>
#include <STEPControl_Reader.hxx>
#include <Standard_Failure.hxx>
#include <StepBasic_Product.hxx>
#include <StepBasic_ProductDefinitionFormation.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDataStd_Name.hxx>
#include <TDataStd_NamedData.hxx>
#include <TCollection_HAsciiString.hxx>
#include <TDF_Label.hxx>
#include <TDocStd_Document.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shape.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_ColorType.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <XSControl_WorkSession.hxx>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>

namespace spark3d::io {

namespace {

/// Open CASCADE keeps its settings for STEP and IGES files and its list of documents once for the whole program. Spark Vault
/// writes STEP files in the background, so only one file at a time is read or written.
std::mutex& ExchangeMutex() {
    static std::mutex mutex;
    return mutex;
}

TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

kernel::Shape FromOcct(const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return {};
    }
    std::ostringstream oss;
    BRepTools::Write(shape, oss);
    auto res = kernel::KernelAdapter::DeserializeBrep(oss.str());
    return res ? res.value : kernel::Shape{};
}

/// Owns a temporary XCAF document. The application keeps every document it creates alive
/// until it is closed, so each import and export must close its own.
class ScopedXcafDocument {
public:
    ScopedXcafDocument() {
        XCAFApp_Application::GetApplication()->NewDocument("MDTV-XCAF", doc_);
    }
    ~ScopedXcafDocument() {
        try {
            XCAFApp_Application::GetApplication()->Close(doc_);
        } catch (const Standard_Failure&) {
            // Nothing useful can be done here, and a destructor must not throw.
        }
    }
    ScopedXcafDocument(const ScopedXcafDocument&) = delete;
    ScopedXcafDocument& operator=(const ScopedXcafDocument&) = delete;

    [[nodiscard]] const opencascade::handle<TDocStd_Document>& Get() const noexcept { return doc_; }

private:
    opencascade::handle<TDocStd_Document> doc_;
};

const char* SchemaString(StepSchema schema) {
    switch (schema) {
    case StepSchema::AP203:
        return "AP203";
    case StepSchema::AP214:
        return "AP214";
    case StepSchema::AP242:
        return "AP242DIS";
    }
    return "AP242DIS";
}

void AddNodeToXcaf(
    const AssemblyNode& node,
    const opencascade::handle<XCAFDoc_ShapeTool>& shapeTool,
    const TDF_Label& parentLabel,
    bool isRoot,
    std::vector<PartInFile>* parts = nullptr) {
    TDF_Label label;
    if (!node.children.empty()) {
        TopoDS_Compound comp;
        BRep_Builder builder;
        builder.MakeCompound(comp);
        label = shapeTool->NewShape();
        TDataStd_Name::Set(label, TCollection_ExtendedString(node.name.c_str(), true));
        for (const auto& child : node.children) {
            AddNodeToXcaf(child, shapeTool, label, false, parts);
        }
        if (!isRoot && !parentLabel.IsNull()) {
            const TDF_Label compLbl = shapeTool->AddComponent(parentLabel, label, TopLoc_Location());
            if (!node.name.empty() && !compLbl.IsNull()) {
                TDataStd_Name::Set(compLbl, TCollection_ExtendedString(node.name.c_str(), true));
            }
        }
    } else {
        // Neither format can hold a body that is triangles only.
        const auto solid = kernel::WithoutMeshes(node.shape);
        const TopoDS_Shape occt = ToOcct(solid);
        if (occt.IsNull()) {
            return;
        }
        label = shapeTool->AddShape(occt, false);
        if (parts) {
            parts->push_back({solid, occt, label, {}});
        }
        if (!node.name.empty()) {
            TDataStd_Name::Set(label, TCollection_ExtendedString(node.name.c_str(), true));
        }
        if (node.hasColor) {
            SetColorOfPart(label, node.color);
        }
        SetMaterialOfPart(label, node);
        if (!node.pmi.empty()) {
            // Persist PMI/metadata via TDataStd_NamedData so OCCT STEPCAFControl_Writer
            // serializes them as STEP GENERAL_PROPERTY / PROPERTY_DEFINITION metadata.
            auto namedData = TDataStd_NamedData::Set(label);
            for (const auto& note : node.pmi) {
                namedData->SetString(
                    TCollection_ExtendedString(note.name.c_str(), true),
                    TCollection_ExtendedString(note.text.c_str(), true));
            }
        }
        if (!isRoot && !parentLabel.IsNull()) {
            const TDF_Label compLbl = shapeTool->AddComponent(parentLabel, label, TopLoc_Location());
            if (!node.name.empty() && !compLbl.IsNull()) {
                TDataStd_Name::Set(compLbl, TCollection_ExtendedString(node.name.c_str(), true));
            }
        }
    }
}

/// Open CASCADE takes each byte of a property for a letter of its own.
std::string TextOfProperty(const TCollection_ExtendedString& read) {
    std::string bytes;
    for (int i = 1; i <= read.Length(); ++i) {
        const auto letter = static_cast<unsigned>(read.Value(i));
        if (letter > 0xFFU) {
            return TCollection_AsciiString(read).ToCString();
        }
        bytes += static_cast<char>(letter);
    }
    const TCollection_AsciiString again(TCollection_ExtendedString(bytes.c_str(), true));
    return bytes == again.ToCString() ? bytes : std::string(TCollection_AsciiString(read).ToCString());
}

AssemblyNode ReadXcafLabel(
    const TDF_Label& label,
    const TopLoc_Location& parentLoc,
    const opencascade::handle<XCAFDoc_ShapeTool>& shapeTool,
    std::vector<PartInFile>* parts = nullptr,
    const WrittenMaterials* materials = nullptr,
    const std::optional<ColorRGBA>& inherited = std::nullopt) {
    AssemblyNode node;
    opencascade::handle<TDataStd_Name> nameAttr;
    if (label.FindAttribute(TDataStd_Name::GetID(), nameAttr)) {
        const TCollection_AsciiString ascii(nameAttr->Get());
        node.name = ascii.ToCString();
    }

    TDF_Label refLabel = label;
    TopLoc_Location localLoc = shapeTool->GetLocation(label);
    const TopLoc_Location worldLoc = parentLoc * localLoc;
    if (shapeTool->IsReference(label)) {
        shapeTool->GetReferredShape(label, refLabel);
        if (refLabel.FindAttribute(TDataStd_Name::GetID(), nameAttr)) {
            const TCollection_AsciiString refAscii(nameAttr->Get());
            const std::string refName = refAscii.ToCString();
            if (!refName.empty() &&
                (node.name.empty() || node.name.starts_with("=>[") || node.name == "SOLID" || node.name == "COMPOUND" ||
                 node.name.rfind("NAUO", 0) == 0)) {
                node.name = refName;
            }
        }
    }

    // What one copy of a part looks like goes before the part itself, and that before its assembly.
    auto color = refLabel == label ? std::nullopt : ColorOfPart(label);
    color = color ? color : ColorOfPart(refLabel);
    color = color ? color : inherited;
    if (color) {
        node.hasColor = true;
        node.color = *color;
    }
    ReadMaterialOfPart(refLabel, materials, node);

    auto readNamedData = [&](const TDF_Label& lbl) {
        opencascade::handle<TDataStd_NamedData> namedData;
        if (lbl.FindAttribute(TDataStd_NamedData::GetID(), namedData) &&
            namedData->HasStrings()) {
            const auto& strings = namedData->GetStringsContainer();
            for (NCollection_DataMap<TCollection_ExtendedString, TCollection_ExtendedString>::Iterator it(strings);
                 it.More(); it.Next()) {
                const std::string keyStr = TextOfProperty(it.Key());
                const std::string valStr = TextOfProperty(it.Value());
                bool dup = false;
                for (const auto& existing : node.pmi) {
                    if (existing.name == keyStr && existing.text == valStr) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    node.pmi.push_back({keyStr, valStr});
                }
            }
        }
    };
    readNamedData(refLabel);
    if (refLabel != label) {
        readNamedData(label);
    }
    if (node.material.empty()) { // Many programs only write it as a property.
        const auto named = std::find_if(node.pmi.begin(), node.pmi.end(), [](const auto& note) {
            return (note.name == "Material" || note.name == "MATERIAL" || note.name == "material") && !note.text.empty();
        });
        node.material = named == node.pmi.end() ? std::string() : named->text;
    }

    if (shapeTool->IsAssembly(refLabel)) {
        NCollection_Sequence<TDF_Label> components;
        shapeTool->GetComponents(refLabel, components);
        for (int i = 1; i <= components.Length(); ++i) {
            auto child = ReadXcafLabel(components.Value(i), worldLoc, shapeTool, parts, materials, color);
            if (child.children.empty() && (child.name.empty() || child.name == "SOLID" || child.name == "COMPOUND" || child.name == "SHELL")) {
                child.name = node.name; // The file names only the product that the shape belongs to.
            }
            node.children.push_back(std::move(child));
        }
    } else {
        TopoDS_Shape shape;
        if (shapeTool->GetShape(refLabel, shape) && !shape.IsNull()) {
            const TopoDS_Shape inFile = shape;
            if (!worldLoc.IsIdentity()) {
                shape = shape.Moved(worldLoc);
            }
            node.shape = FromOcct(shape);
            if (parts) {
                parts->push_back({node.shape, inFile, refLabel, worldLoc});
            }
        }
    }
    return node;
}

void SetDensities(AssemblyNode& node, const std::map<std::string, double>& densities) {
    const auto found = densities.find(node.material);
    node.density = found == densities.end() ? 0.0 : found->second;
    for (auto& child : node.children) {
        SetDensities(child, densities);
    }
}

bool HasProduct(const AssemblyDocument& doc) {
    const auto& product = doc.product;
    return !product.number.empty() || !product.revision.empty() || !product.description.empty();
}

bool WriteCompleted(STEPCAFControl_Writer& writer, const AssemblyDocument& doc, const std::filesystem::path& path) {
    std::ostringstream written;
    if (writer.WriteStream(written) != IFSelect_RetDone) {
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << CompleteStepFile(std::move(written).str(), doc);
    out.close();
    return out.good();
}

} // namespace

kernel::Result<bool> IoPipeline::ExportStep(
    const AssemblyDocument& doc,
    const std::filesystem::path& path,
    StepSchema schema) {
    const std::lock_guard oneAtATime(ExchangeMutex());
    try {
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path());
        }
        STEPControl_Controller::Init(); // Otherwise the first file of a session gets the usual schema.
        Interface_Static::SetCVal("write.step.schema", SchemaString(schema));
        Interface_Static::SetIVal("write.step.assembly", 1);

        const ScopedXcafDocument scopedDoc;
        const opencascade::handle<TDocStd_Document>& xcafDoc = scopedDoc.Get();

        const auto shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());

        std::vector<PartInFile> parts;
        for (const auto& root : doc.roots) {
            AddNodeToXcaf(root, shapeTool, TDF_Label(), true, &parts);
        }
        shapeTool->UpdateAssemblies();
        std::vector<std::string> grades;
        if (schema == StepSchema::AP242) {
            grades = AddAnnotations(doc.annotations, parts, xcafDoc);
        }

        STEPCAFControl_Writer writer;
        writer.SetColorMode(true);
        writer.SetNameMode(true);
        writer.SetPropsMode(true);
        writer.SetMetadataMode(true);
        writer.SetMaterialMode(true);
        if (schema == StepSchema::AP242) {
            writer.SetDimTolMode(true);
        }
        if (!writer.Transfer(xcafDoc, STEPControl_AsIs)) {
            return kernel::Result<bool>::Failure("The parts could not be written");
        }
        CorrectWrittenAnnotations(writer.ChangeWriter().Model(), grades);
        CorrectWrittenDensities(writer.ChangeWriter().Model());
        const bool isComplete = schema != StepSchema::AP242 || (doc.annotations.empty() && doc.views.empty() && !HasProduct(doc));
        if (isComplete ? writer.Write(process::PathToUtf8(path).c_str()) != IFSelect_RetDone : !WriteCompleted(writer, doc, path)) {
            return kernel::Result<bool>::Failure("The STEP file could not be written");
        }
        return kernel::Result<bool>::Success(true);
    } catch (const Standard_Failure& ex) {
        return kernel::Result<bool>::Failure(
            std::string("The file could not be written. ") + (ex.what() ? ex.what() : "unknown"));
    }
}

namespace {

/// Reads a STEP or IGES file into the reader. A damaged file can make Open CASCADE use an entity that is not there.
template <class Reader>
bool ReadFile(Reader& reader, const std::filesystem::path& path) {
    const std::string name = process::PathToUtf8(path);
    bool isRead = false;
    kernel::GuardLibrary([&] { isRead = reader.ReadFile(name.c_str()) == IFSelect_RetDone; });
    return isRead;
}

/// Nothing for a file without annotations, and for one that is too large to be held as a text beside its shapes.
std::optional<PreparedStepFile> Prepared(const std::filesystem::path& path) {
    constexpr std::uintmax_t kMost = std::uintmax_t{1} << 29U;
    std::error_code error;
    if (const auto size = std::filesystem::file_size(path, error); error || size > kMost) {
        return std::nullopt;
    }
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return PrepareStepFile(std::move(text));
}

bool ReadText(STEPCAFControl_Reader& reader, const std::filesystem::path& path, const std::string& text) {
    std::istringstream in(text);
    bool isRead = false;
    kernel::GuardLibrary([&] { isRead = reader.ReadStream(process::PathToUtf8(path).c_str(), in) == IFSelect_RetDone; });
    return isRead;
}

/// The views of the file, with the places of their annotations in `doc` instead of the numbers of the pictures.
void TakeViews(const PreparedStepFile& file, AssemblyDocument& doc) {
    for (auto view : file.views) {
        std::vector<std::size_t> places;
        for (const auto number : view.annotations) {
            const auto found = std::find_if(doc.annotations.begin(), doc.annotations.end(), [&](const auto& one) { return one.number > 0 && static_cast<std::size_t>(one.number) == number; });
            if (found != doc.annotations.end()) {
                places.push_back(static_cast<std::size_t>(found - doc.annotations.begin()));
            }
        }
        view.annotations = std::move(places);
        doc.views.push_back(std::move(view));
    }
}

/// The number and revision of a file with one part. Many programs write the name of the part as its number.
StepProduct ProductIn(const opencascade::handle<Interface_InterfaceModel>& model) {
    StepProduct out;
    int count = 0;
    const auto text = [](const opencascade::handle<TCollection_HAsciiString>& value) { return value.IsNull() ? std::string() : std::string(value->ToCString()); };
    for (int i = 1; i <= model->NbEntities(); ++i) {
        if (const auto made = opencascade::handle<StepBasic_ProductDefinitionFormation>::DownCast(model->Value(i)); !made.IsNull() && !made->OfProduct().IsNull()) {
            const auto product = made->OfProduct();
            const auto number = text(product->Id());
            out = {number == text(product->Name()) ? std::string() : number, text(made->Id()), text(product->Description())};
            ++count;
        }
    }
    return count == 1 ? out : StepProduct{};
}

/// Makes the shapes of what was read, with the same protection
template <class Reader>
bool Transfer(Reader& reader, const opencascade::handle<TDocStd_Document>& document) {
    bool isMade = false;
    kernel::GuardLibrary([&] { isMade = reader.Transfer(document); });
    return isMade;
}

/// Parts of a STEP file can be in other files, which Open CASCADE reads by itself, and those can name
/// more. Finds the first of them that is on another computer than `path`, before anything reads it.
std::string ForeignServer(const opencascade::handle<XSControl_WorkSession>& session, const std::filesystem::path& path,
                          std::set<std::filesystem::path>& known) {
    STEPConstruct_ExternRefs links(session);
    links.LoadExternRefs();
    const auto own = package::ServerOf(process::PathToUtf8(path));
    for (int i = 1; i <= links.NbExternRefs(); ++i) {
        const char* const name = links.FileName(i);
        const std::string file = name ? name : "";
        if (const auto server = package::ServerOf(file); !server.empty() && server != own) {
            return server;
        }
        std::error_code failed;
        const auto part = (path.parent_path() / std::filesystem::path(std::u8string(file.begin(), file.end()))).lexically_normal();
        if (!std::filesystem::is_regular_file(part, failed) || !known.insert(part).second) {
            continue;
        }
        STEPControl_Reader reader;
        if (!HasEndlessEdges(part) && !HasRepeatedNumbers(part) && ReadFile(reader, part)) {
            if (auto server = ForeignServer(reader.WS(), part, known); !server.empty()) {
                return server;
            }
        }
    }
    return {};
}

} // namespace

kernel::Result<AssemblyDocument> IoPipeline::ImportStep(const std::filesystem::path& path) {
    const std::lock_guard oneAtATime(ExchangeMutex());
    if (!std::filesystem::exists(path)) {
        return kernel::Result<AssemblyDocument>::Failure("The file was not found");
    }
    if (HasEndlessEdges(path)) {
        return kernel::Result<AssemblyDocument>::Failure("The file is damaged. An edge stands for itself");
    }
    if (HasRepeatedNumbers(path)) {
        return kernel::Result<AssemblyDocument>::Failure("The file is damaged. Several of its entities have the same number");
    }
    try {
        const ScopedXcafDocument scopedDoc;
        const opencascade::handle<TDocStd_Document>& xcafDoc = scopedDoc.Get();

        STEPCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(true);
        reader.SetPropsMode(true);
        reader.SetMetaMode(true);
        reader.SetProductMetaMode(true);
        reader.SetMatMode(true);
        reader.SetGDTMode(true);

        const auto prepared = Prepared(path);
        if (prepared ? !ReadText(reader, path, prepared->text) : !ReadFile(reader, path)) {
            return kernel::Result<AssemblyDocument>::Failure("This is not a readable STEP file");
        }
        const auto whole = std::filesystem::absolute(path);
        std::set<std::filesystem::path> known{whole};
        if (const auto server = ForeignServer(reader.Reader().WS(), whole, known); !server.empty()) {
            return kernel::Result<AssemblyDocument>::Failure(
                "Some of its parts are in files on another computer (" + server + "). Export it as one file");
        }
        if (!Transfer(reader, xcafDoc)) {
            return kernel::Result<AssemblyDocument>::Failure("The parts of the file could not be read");
        }

        const auto shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());

        NCollection_Sequence<TDF_Label> freeShapes;
        shapeTool->GetFreeShapes(freeShapes);

        AssemblyDocument doc;
        std::vector<PartInFile> parts;
        doc.name = process::PathToUtf8(path.stem());
        const auto materials = ReadMaterials(reader.Reader().WS()->Model());
        for (int i = 1; i <= freeShapes.Length(); ++i) {
            doc.roots.push_back(ReadXcafLabel(freeShapes.Value(i), TopLoc_Location(), shapeTool, &parts, &materials));
        }
        const auto densities = ReadDensities(reader.Reader().WS()->Model());
        for (auto& root : doc.roots) {
            SetDensities(root, densities);
        }
        doc.annotations = ReadAnnotations(parts, xcafDoc, reader.Reader().WS()->Model(), prepared ? prepared->tolerances : std::map<int, ToleranceInFile>{});
        doc.product = ProductIn(reader.Reader().WS()->Model());
        if (prepared) {
            TakeViews(*prepared, doc);
        }
        return kernel::Result<AssemblyDocument>::Success(std::move(doc));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<AssemblyDocument>::Failure(
            std::string("The file could not be read. ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<bool> IoPipeline::ExportIges(
    const AssemblyDocument& doc,
    const std::filesystem::path& path) {
    const std::lock_guard oneAtATime(ExchangeMutex());
    try {
        if (!path.parent_path().empty()) {
            std::filesystem::create_directories(path.parent_path());
        }
        const ScopedXcafDocument scopedDoc;
        const opencascade::handle<TDocStd_Document>& xcafDoc = scopedDoc.Get();

        const auto shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());
        for (const auto& root : doc.roots) {
            AddNodeToXcaf(root, shapeTool, TDF_Label(), true);
        }
        shapeTool->UpdateAssemblies();

        IGESCAFControl_Writer writer;
        writer.SetColorMode(true);
        writer.SetNameMode(true);
        if (!writer.Transfer(xcafDoc)) {
            return kernel::Result<bool>::Failure("The parts could not be written");
        }
        // Open CASCADE fills in the name of the computer's user as the author.
        IGESData_GlobalSection header = writer.Model()->GlobalSection();
        header.SetAuthorName(new TCollection_HAsciiString(""));
        header.SetCompanyName(new TCollection_HAsciiString(""));
        writer.Model()->SetGlobalSection(header);
        if (!writer.Write(process::PathToUtf8(path).c_str())) {
            return kernel::Result<bool>::Failure("The IGES file could not be written");
        }
        return kernel::Result<bool>::Success(true);
    } catch (const Standard_Failure& ex) {
        return kernel::Result<bool>::Failure(
            std::string("The file could not be written. ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<AssemblyDocument> IoPipeline::ImportIges(const std::filesystem::path& path) {
    const std::lock_guard oneAtATime(ExchangeMutex());
    if (!std::filesystem::exists(path)) {
        return kernel::Result<AssemblyDocument>::Failure("The file was not found");
    }
    try {
        const ScopedXcafDocument scopedDoc;
        const opencascade::handle<TDocStd_Document>& xcafDoc = scopedDoc.Get();

        IGESCAFControl_Reader reader;
        reader.SetColorMode(true);
        reader.SetNameMode(true);
        if (!ReadFile(reader, path)) {
            return kernel::Result<AssemblyDocument>::Failure("This is not a readable IGES file");
        }
        if (!Transfer(reader, xcafDoc)) {
            return kernel::Result<AssemblyDocument>::Failure("The parts of the file could not be read");
        }

        const auto shapeTool = XCAFDoc_DocumentTool::ShapeTool(xcafDoc->Main());
        NCollection_Sequence<TDF_Label> freeShapes;
        shapeTool->GetFreeShapes(freeShapes);

        AssemblyDocument doc;
        doc.name = process::PathToUtf8(path.stem());
        for (int i = 1; i <= freeShapes.Length(); ++i) {
            doc.roots.push_back(ReadXcafLabel(freeShapes.Value(i), TopLoc_Location(), shapeTool));
        }
        return kernel::Result<AssemblyDocument>::Success(std::move(doc));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<AssemblyDocument>::Failure(
            std::string("The file could not be read. ") + (ex.what() ? ex.what() : "unknown"));
    }
}

kernel::Result<bool> IoPipeline::ExportBrep(
    const kernel::Shape& shape,
    const std::filesystem::path& path) {
    const auto text = kernel::KernelAdapter::SerializeBrep(shape);
    if (!text) {
        return kernel::Result<bool>::Failure(text.error);
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        return kernel::Result<bool>::Failure("The file could not be written");
    }
    ofs.write(text.value.data(), static_cast<std::streamsize>(text.value.size()));
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<kernel::Shape> IoPipeline::ImportBrep(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return kernel::Result<kernel::Shape>::Failure("The file could not be opened");
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return kernel::KernelAdapter::DeserializeBrep(oss.str());
}

} // namespace spark3d::io
