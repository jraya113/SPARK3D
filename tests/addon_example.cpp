// An add-on for the tests, with the C++ part of the add-on kit. Its commands are in addon_tests.cpp and
// desktop_addon_tests.cpp.
#include "spark3d/addon/addon.hpp"

#ifdef SPARK3D_EXAMPLE_HAS_QT
#include <QLabel>
#endif

namespace {

class Example final : public spark3d::addon::Addon {
public:
    explicit Example(const spark3d::addon::Host& spark3d)
        : Addon(spark3d) {
        Say("started");
    }
    ~Example() override {
        try {
            Say("stopped");
        } catch (const spark3d::addon::Error&) {
            return; // SPARK3D is closing already.
        }
    }

    void Run(std::string_view command, const std::string& values) override {
        if (command == "call") {
            // "file:NAME" gives the argument "file". The answer comes back as an error, so that a test can read it.
            const auto given = Text(values, "arguments");
            throw spark3d::addon::Error(host.Call(Text(values, "function"), given.starts_with("file:") ? R"({"file": ")" + given.substr(5) + "\"}" : "{}"));
        } else if (command == "boxes") {
            for (int i = 0; i < 2; ++i) {
                host.Call("model.add_feature", R"({"type": "Box", "dx": 10, "dy": 10, "dz": 10})");
            }
        } else if (command == "half") {
            host.Call("model.add_feature", R"({"type": "Box", "dx": 10, "dy": 10, "dz": 10})");
            throw spark3d::addon::Error("Stopped <b>half way</b>");
#ifdef SPARK3D_EXAMPLE_HAS_QT
        } else if (command == "panel") {
            host.ShowPanel("main", "Example Panel", new QLabel(QStringLiteral("Hello")));
#endif
        } else if (command == "echo") {
            throw spark3d::addon::Error(values);
        } else {
            throw 5; // Not even an exception
        }
    }
    void Changed(std::string_view what) override { Say("changed " + std::string(what)); }

private:
    void Say(const std::string& text) const { host.Call("ui.status", R"({"text": "Example )" + text + "\"}"); }
    static std::string Text(const std::string& json, const std::string& name) {
        const auto start = json.find(':', json.find('"' + name + '"'));
        const auto first = json.find('"', start) + 1;
        return json.substr(first, json.find('"', first) - first);
    }
};

} // namespace

SPARK3D_ADDON(Example)
