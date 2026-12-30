// An add-on for the tests, with the C++ part of the add-on kit. Its commands are in desktop_addon_tests.cpp.
#include "spark3d/addon/addon.hpp"

#include <chrono>
#include <cstdlib>
#include <thread>

namespace {

using spark3d::addon::Error;

class Example final : public spark3d::addon::Addon {
public:
    explicit Example(spark3d::addon::Host& host)
        : Addon(host) {
        Say("started");
    }
    ~Example() override {
        while (stays_) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }

    void Run(const std::string& command, const Json& values) override {
        if (command == "call") {
            // The answer comes back as an error, so that a test can read it.
            const auto arguments = values["arguments"].Text();
            throw Error(spark3d.Call(values["function"].Text(), arguments.empty() ? Json::Object() : Json::Parse(arguments)).Write());
        }
        if (command == "boxes" || command == "half") {
            AddBox();
            if (command == "half") {
                throw Error("Stopped <b>half way</b>");
            }
            AddBox();
        } else if (command == "echo") {
            throw Error(values.Write());
        } else if (command == "panel") {
            ShowPanel(3);
        } else if (command == "crash") {
            AddBox();
            std::cerr << "First line\nIt went wrong" << std::endl;
            std::_Exit(3);
        } else if (command == "leave") {
            std::_Exit(0);
        } else if (command == "hang") {
            AddBox();
            for (;;) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
            }
        } else if (command == "stay") {
            stays_ = true;
        } else if (command == "noise") {
            std::cout << "Hello\n{\"id\": 77}\n{\"unfinished\n" << std::flush;
            AddBox();
        }
    }
    void Pressed(const std::string& panel, const std::string& button, const Json& values) override {
        if (button == "more") {
            ShowPanel(values["count"].Number() + 1);
            AddBox();
            AddBox();
        } else if (button != "quiet") {
            throw Error(panel + " " + button + " " + values.Write());
        }
    }
    void Changed(const std::string& what) override { Say("changed " + what); }

private:
    void Say(const std::string& text) { spark3d.Call("ui.status", {{"text", "Example " + text}}); }
    void AddBox() { spark3d.Call("model.add_feature", {{"type", "Box"}, {"dx", 10}, {"dy", 10}, {"dz", 10}}); }
    void ShowPanel(double count) {
        spark3d.Call("panel.show", {{"id", "main"}, {"title", "Example Panel"}, {"items", Json::List{
            Json{{"kind", "note"}, {"text", "Hello <b>you</b>"}},
            Json{{"kind", "length"}, {"name", "size"}, {"label", "Size"}, {"value", 20}},
            Json{{"kind", "count"}, {"name", "count"}, {"label", "Count"}, {"value", count}},
            Json{{"kind", "table"}, {"name", "list"}, {"columns", Json::List{"Name", "Size"}}, {"rows", Json::List{Json::List{"a", count}, Json::List{"b", 2.5}}}},
            Json{{"kind", "button"}, {"name", "more"}, {"label", "More"}},
            Json{{"kind", "button"}, {"name", "quiet"}, {"label", "Quiet"}},
            Json{{"kind", "button"}, {"name", "tell"}, {"label", "Tell"}}}}});
    }

    bool stays_ = false; // Also when SPARK3D wants it to end
};

} // namespace

SPARK3D_ADDON(Example)
