// Prints the drawing operations of the notebook screen for a sample situation, one per line (tab separated):
//   kind x y w h color texture sliced text
// tools/preview/render.py turns that into a PNG with the real art, so the screen can be looked at without a phone.
//   preview_ops <scenario> <width> <height> <pack folder>      scenarios: book editing empty books name
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "BookUi.hpp"
#include "Resources.hpp"

using namespace nb;
namespace fs = std::filesystem;

int main(int argc, char** argv) {
    if (argc < 5) {
        std::fprintf(stderr, "usage: %s <book|editing|empty|books|name> <width> <height> <pack folder>\n", argv[0]);
        return 2;
    }
    const std::string scenario = argv[1];
    const float width = static_cast<float>(std::atof(argv[2])), height = static_cast<float>(std::atof(argv[3]));
    const fs::path pack = argv[4];

    const fs::path dir = fs::temp_directory_path() / "notebook_preview_lib";
    fs::remove_all(dir);
    Library lib(dir);
    Notebook nb(lib);
    nb.open();

    const auto bytes = readWholeFile(pack / "textures/notebook/font/default8.png");
    BitmapFont font;
    const auto img = decodePng(std::vector<uint8_t>(bytes.begin(), bytes.end()));
    if (!img || !font.load(*img)) {
        std::fprintf(stderr, "cannot read %s/textures/notebook/font/default8.png\n", pack.string().c_str());
        return 1;
    }
    BookUi ui(nb, font);
    ui.layout(width, height);
    ui.reset();
    auto center = [&](int w) { return std::make_pair(ui.rect(w).x + ui.rect(w).w / 2, ui.rect(w).y + ui.rect(w).h / 2); };
    auto tap = [&](int w) {
        const auto [x, y] = center(w);
        ui.touch(BookUi::TouchKind::Down, x, y);
        ui.touch(BookUi::TouchKind::Up, x, y);
    };

    if (scenario != "empty") {
        nb.setPageTextAt(0, "Base coordinates\n\nOverworld: 120, 64, -300\nNether portal: 15, 70, -37\nVillage: -210, 70, 88\n\nTo do: bring iron and bread.");
        nb.addPage();
        nb.setPageTextAt(1, "Redstone notes\nClock: observer + repeater,\ntwo ticks per pulse.");
        nb.goTo(0);
        ui.sync();
    }
    const int extra = scenario == "books" ? 7 : scenario == "empty" ? 0 : 2;
    const char* names[] = {"Redstone notes", "Base coords", "Farm ideas", "Trip log", "Enchants", "Shopping", "Ideas"};
    for (int i = 0; i < extra; ++i) {
        nb.setNameField(names[i]);
        ui.sync();
        tap(BookUi::kNewBook);
    }
    if (extra) {
        nb.setNameField("default");
        nb.gotoBook("default");
        ui.sync();
    }
    if (scenario == "editing") {
        const auto& r = ui.rect(BookUi::kTextL);
        ui.touch(BookUi::TouchKind::Down, r.x + 40, r.y + 30);
        ui.touch(BookUi::TouchKind::Up, r.x + 40, r.y + 30);
    } else if (scenario == "name") {
        tap(BookUi::kName);
    }

    for (const UiOp& op : ui.draw()) {
        const char* kind = op.kind == UiOp::Kind::Fill ? "fill" : op.kind == UiOp::Kind::Image ? "image" : "text";
        std::printf("%s\t%.1f\t%.1f\t%.1f\t%.1f\t%08x\t%s\t%d\t%s\n", kind, op.x, op.y, op.w, op.h, op.color, op.tex.c_str(),
                    op.sliced ? 1 : 0, op.text.c_str());
    }
    fs::remove_all(dir);
    return 0;
}
