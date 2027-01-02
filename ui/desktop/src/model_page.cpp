#include "model_page.hpp"

#ifdef SPARK3D_HAS_PRESENTATION

#include "document_exports.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/mbd/annotation_views.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/step_annotations.hpp"
#include "spark3d/mbd/step_views.hpp"
#include "spark3d/mbd/weld_symbols.hpp"

#include <nlohmann/json.hpp>

#include <QFile>
#include <QMap>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <fstream>

static void TakePageFiles() { Q_INIT_RESOURCE(model_page); } // Outside of any namespace, as Qt wants it

namespace spark3d::ui::desktop {

using json = nlohmann::json;
using kernel::Vec3;

namespace {

QByteArray PageFile(const char* name) {
    QFile file(QStringLiteral(":/spark3d/page/") + QString::fromLatin1(name));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/// The places of the faces that an annotation is about
std::vector<std::pair<std::size_t, int>> FacesOf(const mbd::Annotation& item, const document::ICommandSession& session, const std::vector<SharedPart>& parts) {
    std::vector<std::pair<std::size_t, int>> out;
    for (const auto* some : {&item.on, &item.also}) {
        for (const auto& on : *some) {
            const auto part = std::ranges::find(parts, on.body, &SharedPart::body);
            const auto index = on.edge || part == parts.end() ? std::nullopt : session.ResolveFaceIndex(on.body, on.item);
            if (index) {
                out.emplace_back(static_cast<std::size_t>(part - parts.begin()), *index);
            }
        }
    }
    return out;
}

/// Without what is hidden, and without what is on parts that the page does not show
void LeaveOutHidden(mbd::AnnotationSet& set, const std::vector<SharedPart>& parts) {
    std::erase_if(set.items, [&](const auto& item) {
        return item.hidden || std::ranges::any_of(item.on, [&](const auto& on) { return std::ranges::find(parts, on.body, &SharedPart::body) == parts.end(); });
    });
}

/// How the list names an annotation
std::string NameOf(const io::StepAnnotation& written) {
    if (written.kind == io::StepAnnotation::Kind::Datum) {
        return "Datum " + written.text.substr(0, written.text.find(io::kLetterNumber));
    }
    return written.text.starts_with(io::kNoteText) ? written.text.substr(io::kNoteText.size()) : written.text;
}

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

Vec3 Unit(const Vec3& v) {
    const double length = std::sqrt(Dot(v, v));
    return length > 0.0 ? Vec3{v.x / length, v.y / length, v.z / length} : Vec3{0.0, 0.0, 1.0};
}

json Numbers(const Vec3& v) { return {v.x, v.y, v.z}; }

json JsonOf(const io::StepView& view) {
    const Vec3 back = Unit({view.eye.x - view.target.x, view.eye.y - view.target.y, view.eye.z - view.target.z});
    const double along = Dot(view.up, back);
    const Vec3 up = Unit({view.up.x - along * back.x, view.up.y - along * back.y, view.up.z - along * back.z});
    json out{{"name", view.name},
             {"camera", {{"target", Numbers(view.target)}, {"back", Numbers(back)}, {"up", Numbers(up)}, {"height", view.height}, {"flat", !view.perspective}}},
             {"annotations", view.annotations},
             {"cut", nullptr}};
    if (view.cut) {
        const Vec3 away = Unit(view.cut->away);
        out["cut"] = {away.x, away.y, away.z, Dot(away, view.cut->at)};
    }
    return out;
}

/// The texts and views, and the corners of all lines beside them
json JsonOf(const ModelPage& page, QByteArray& corners) {
    json annotations = json::array();
    int count = 0;
    for (const auto& written : page.annotations) {
        json lines = json::array();
        json fills = json::array();
        for (std::size_t i = 0; i < written.lines.size(); ++i) {
            const auto size = static_cast<int>(written.lines[i].size());
            (i + written.filled >= written.lines.size() ? fills : lines).push_back({count, size});
            count += size;
            for (const auto& p : written.lines[i]) {
                for (const double value : {p.x, p.y, p.z}) {
                    const auto little = qToLittleEndian(static_cast<float>(value));
                    corners.append(reinterpret_cast<const char*>(&little), sizeof(little)); // The bytes as the browser reads them
                }
            }
        }
        json faces = json::array();
        for (const auto& [part, face] : written.faces) {
            faces.push_back({part, face});
        }
        annotations.push_back({{"text", written.text}, {"lines", std::move(lines)}, {"fills", std::move(fills)}, {"faces", std::move(faces)}});
    }
    json views = json::array();
    for (const auto& view : page.views) {
        views.push_back(JsonOf(view));
    }
    json about = json::array();
    for (const auto& [name, text] : page.about) {
        if (name != mbd::kNotesName) {
            about.push_back({name, text});
        }
    }
    return {{"about", std::move(about)}, {"notes", mbd::TextOf(page.about, mbd::kNotesName)}, {"annotations", std::move(annotations)}, {"views", std::move(views)}};
}

/// Puts the texts into the places in double braces. In one pass, so that a text with such braces stays as it is.
QByteArray Filled(const QByteArray& form, const QMap<QByteArray, QByteArray>& texts) {
    QByteArray out;
    for (qsizetype at = 0;;) {
        const auto start = form.indexOf("{{", at);
        const auto end = start < 0 ? -1 : form.indexOf("}}", start);
        if (end < 0) {
            return out + form.mid(at);
        }
        out += form.mid(at, start - at) + texts.value(form.mid(start + 2, end - start - 2));
        at = end + 2;
    }
}

} // namespace

ModelPage PageOf(const document::ICommandSession& session, const std::string& title, std::vector<SharedPart> parts, const viewport::CameraState& camera) {
    ModelPage page;
    page.title = title;
    page.camera = camera;
    page.parts = std::move(parts);
    const mbd::PartFeatures part(session);
    auto set = mbd::AnnotationsOf(session, part);
    page.about = mbd::ProductDataOf(session, set.value);
    io::AssemblyDocument drawn;
    std::vector<std::vector<std::pair<std::size_t, int>>> faces;
    std::map<int, std::size_t> places;
    if (set) {
        LeaveOutHidden(set.value, page.parts);
        places = mbd::AddToFile(set.value, part, TextAsLines, drawn);
        faces.resize(drawn.annotations.size());
        for (const auto& [id, place] : places) {
            faces[place] = FacesOf(mbd::OnEqualHoles(*set.value.Find(id), part), session, page.parts);
        }
    }
    auto onParts = mbd::ComponentAnnotations(session);
    std::vector<std::string> bodies;
    for (const auto& each : page.parts) {
        bodies.push_back(each.body);
        drawn.roots.push_back({each.name, each.shape, {}, false, {}, {}});
    }
    const auto always = mbd::AddPartsToFile(onParts, part, bodies, TextAsLines, drawn);
    for (std::size_t i = 0; i < drawn.annotations.size(); ++i) {
        auto& from = drawn.annotations[i];
        page.annotations.push_back({NameOf(from), std::move(from.lines), from.filled, i < faces.size() ? std::move(faces[i]) : std::vector<std::pair<std::size_t, int>>{}});
    }
    mbd::AddViewsToFile(document::ReadRepresentations(session), places, always, drawn);
    page.views = std::move(drawn.views);
    return page;
}

kernel::Result<QByteArray> ModelPageText(const ModelPage& page) {
    using Out = kernel::Result<QByteArray>;
    TakePageFiles();
    const auto model = WriteSharedView(page.parts, page.camera, true);
    if (!model) {
        return model;
    }
    QByteArray corners;
    auto data = QByteArray::fromStdString(JsonOf(page, corners).dump(-1, ' ', true, json::error_handler_t::replace));
    data.replace("<", "\\u003c"); // So that no text can end the script
    const auto form = PageFile("model_page.html");
    if (form.isEmpty()) {
        return Out::Failure("The form of the page is missing");
    }
    return Out::Success(Filled(form, {{"nonce", QUuid::createUuid().toByteArray(QUuid::Id128)},
                                      {"title", QString::fromStdString(page.title).toHtmlEscaped().toUtf8()},
                                      {"style", PageFile("model_page.css")},
                                      {"scene", PageFile("scene.js")},
                                      {"script", PageFile("model_page.js")},
                                      {"page", data},
                                      {"model", model.value.toBase64()},
                                      {"lines", corners.toBase64()}}));
}

kernel::Result<bool> WriteModelPage(const ModelPage& page, const std::filesystem::path& file) {
    using Out = kernel::Result<bool>;
    const auto text = ModelPageText(page);
    if (!text) {
        return Out::Failure(text.error);
    }
    std::ofstream out(file, std::ios::binary);
    out.write(text.value.constData(), text.value.size());
    out.close();
    return out ? Out::Success(true) : Out::Failure("The file could not be written");
}

} // namespace spark3d::ui::desktop

#endif
