#include "SaveMenu.h"

#include <algorithm>
#include <iostream>

#include "../UI/TextAlignment.h"
#include "../UI/TextRenderUtils.h"

namespace
{
    using namespace Rampage;
    namespace fs = std::filesystem;
    constexpr int RowHeight = 7, VisibleRows = 19;
    constexpr Rect List(25, 39, 251, RowHeight * VisibleRows);
    constexpr Rect Track(281, 51, 8, 109), Continue(111, 178, 86, 22);
    constexpr Rect Confirm(61, 110, 91, 13), Cancel(168, 110, 91, 13);
    constexpr Color Ink(185, 202, 255), Highlight(45, 54, 100), Panel(9, 15, 44);
}

Rampage::SaveMenu::SaveMenu(fs::path directory) : directory(std::move(directory)) {}

int Rampage::SaveMenu::rowCount() const
{
    return static_cast<int>(slots.size()) + (mode == Mode::Save);
}

const Rampage::SaveSlot *Rampage::SaveMenu::selectedSlot() const
{
    const int i = selection - (mode == Mode::Save);
    return i >= 0 && i < static_cast<int>(slots.size()) ? &slots[i] : nullptr;
}

void Rampage::SaveMenu::select(int row)
{
    selection = std::clamp(row, 0, std::max(0, rowCount() - 1));
    first = std::clamp(first, selection - VisibleRows + 1, selection);
    first = std::clamp(first, 0, std::max(0, rowCount() - VisibleRows));
    ++revision;
}

void Rampage::SaveMenu::refresh()
{
    slots = listSaves(directory);
    select(selection);
}

void Rampage::SaveMenu::open(Mode newMode)
{
    mode = newMode;
    prompt = Prompt::Browse;
    selection = first = 0;
    status.clear();
    slots.clear();
    ++revision;
    try
    {
        refresh();
    }
    catch (const std::filesystem::filesystem_error &e)
    {
        std::cerr << e.what() << '\n';
        status = "Cannot read save directory";
    }
}

Rampage::SaveMenu::Result Rampage::SaveMenu::cancel()
{
    if (prompt == Prompt::Browse) return Result::Back;
    prompt = Prompt::Browse;
    status.clear();
    ++revision;
    return Result::Stay;
}

Rampage::SaveMenu::Result Rampage::SaveMenu::accept(GameSession &game)
{
    ++revision;
    status.clear();
    const SaveSlot *slot = selectedSlot();
    try
    {
        if (prompt == Prompt::Browse)
        {
            if (mode == Mode::Save)
            {
                description = slot && slot->floor != 0 ? slot->description : "";
                selectText = !description.empty();
                prompt = Prompt::Description;
            }
            else if (slot)
            {
                if (mode == Mode::Load)
                {
                    game = loadGame(slot->file);
                    return Result::Loaded;
                }
                prompt = Prompt::Delete;
            }
            return Result::Stay;
        }
        if (prompt == Prompt::Description)
        {
            if (description.find_first_not_of(' ') == std::string::npos)
            {
                status = "Enter a file description";
                return Result::Stay;
            }
            if (slot)
            {
                prompt = Prompt::Overwrite;
                return Result::Stay;
            }
        }
        if (prompt == Prompt::Delete)
        {
            if (!fs::remove(slot->file)) throw std::runtime_error("Save file no longer exists");
            status = "Game deleted";
        }
        else
        {
            saveGame(directory, slot ? slot->file : fs::path{}, description, game);
            status = "Game saved";
        }
        prompt = Prompt::Browse;
        refresh();
    }
    catch (const fs::filesystem_error &e)
    {
        std::cerr << e.what() << '\n';
        status = "Cannot access save file";
    }
    catch (const std::runtime_error &e)
    {
        status = e.what();
    }
    return Result::Stay;
}

void Rampage::SaveMenu::text(std::string_view input)
{
    if (!editing()) return;
    for (char c : input)
    {
        if (c < ' ' || c > '~') continue;
        if (selectText) description.clear();
        selectText = false;
        if (description.size() < SaveDescriptionLength) description.push_back(c);
    }
    status.clear();
    ++revision;
}

void Rampage::SaveMenu::scroll(int rows)
{
    if (prompt != Prompt::Browse) return;
    first = std::clamp(first + rows, 0, std::max(0, rowCount() - VisibleRows));
    select(std::clamp(selection, first, first + VisibleRows - 1));
}

Rampage::SaveMenu::Result Rampage::SaveMenu::key(SDL_Keycode key, GameSession &game)
{
    if (key == SDLK_ESCAPE) return cancel();
    if (key == SDLK_RETURN || key == SDLK_KP_ENTER) return accept(game);
    if (prompt == Prompt::Overwrite || prompt == Prompt::Delete)
    {
        if (key == SDLK_y) return accept(game);
        if (key == SDLK_n) return cancel();
    }
    else if (editing() && key == SDLK_BACKSPACE && !description.empty())
    {
        if (selectText) description.clear();
        else description.pop_back();
        selectText = false;
        ++revision;
    }
    else if (prompt == Prompt::Browse)
    {
        switch (key)
        {
        case SDLK_UP: select(selection - 1); break;
        case SDLK_DOWN: select(selection + 1); break;
        case SDLK_PAGEUP: first -= VisibleRows; select(selection - VisibleRows); break;
        case SDLK_PAGEDOWN: first += VisibleRows; select(selection + VisibleRows); break;
        case SDLK_HOME: select(0); break;
        case SDLK_END: select(rowCount() - 1); break;
        }
    }
    return Result::Stay;
}

Rampage::SaveMenu::Result Rampage::SaveMenu::click(Int2 point, GameSession &game)
{
    if (prompt != Prompt::Browse)
    {
        if (Confirm.contains(point)) return accept(game);
        if (Cancel.contains(point) || Continue.contains(point)) return cancel();
    }
    else if (Continue.contains(point)) return cancel();
    else if (Rect(279, 35, 12, 15).contains(point)) scroll(-1);
    else if (Rect(279, 160, 12, 15).contains(point)) scroll(1);
    else if (Track.contains(point)) scroll((point.y - Track.y) * std::max(0, rowCount() - VisibleRows) / (Track.height - 1) - first);
    else if (List.contains(point))
    {
        const int row = first + (point.y - List.y) / RowHeight;
        if (row < rowCount())
        {
            select(row);
            return accept(game);
        }
    }
    return Result::Stay;
}

void Rampage::SaveMenu::draw(Span2D<uint32_t> pixels, const FontDefinition &font) const
{
    const auto fill = [&](Rect rect, Color color) {
        pixels.slice(rect.x, rect.y, rect.width, rect.height).fill(color.toRGBA());
    };
    const auto label = [&](int x, int y, std::string_view str, int width) {
        while (!str.empty() && TextRenderUtils::getLinePixelWidth(str, font) > width) str.remove_suffix(1);
        TextRenderUtils::drawTextLine(str, font, x, y, Ink, nullptr, nullptr, pixels);
    };
    const char *title = mode == Mode::Load ? "Load game" : mode == Mode::Save ? "Save game" : "Delete game";
    label(25, 6, status.empty() ? title : status, 270);
    for (int row = first; row < std::min(first + VisibleRows, rowCount()); ++row)
    {
        const int y = List.y + (row - first) * RowHeight;
        if (row == selection) fill(Rect(List.x, y, List.width, RowHeight), Highlight);
        if (row == 0 && mode == Mode::Save)
        {
            label(29, y, "<< NEW FILE >>", 160);
            continue;
        }
        const auto &slot = slots[row - (mode == Mode::Save)];
        label(29, y, slot.description, 160);
        if (slot.floor > 0)
        {
            label(192, y, std::to_string(slot.floor), 46);
            const auto score = std::to_string(slot.score);
            const int scoreX = std::min(244, List.getRight() - TextRenderUtils::getLinePixelWidth(score, font));
            label(scoreX, y, score, List.getRight() - scoreX);
        }
    }
    if (rowCount() == 0) label(29, List.y, "No saved games", List.width);
    if (rowCount() > VisibleRows)
    {
        const int height = std::max(3, Track.height * VisibleRows / rowCount());
        const int y = Track.y + first * (Track.height - height) / (rowCount() - VisibleRows);
        fill(Rect(Track.x, y, Track.width, height), Highlight);
    }
    if (prompt == Prompt::Browse) return;
    fill(Rect(48, 73, 224, 55), Highlight);
    fill(Rect(49, 74, 222, 53), Panel);
    const bool edit = editing(), erase = prompt == Prompt::Delete;
    label(61, 80, edit ? "File description" : erase ? "Delete this file?" : "Overwrite this file?", 200);
    if (edit) fill(Rect(60, 92, 200, 11), selectText ? Highlight : Colors::Black);
    const std::string name = erase ? selectedSlot()->description : description;
    label(62, 94, edit && !selectText && name.size() < SaveDescriptionLength ? name + "_" : name, 197);
    const auto button = [&](Rect bounds, std::string_view caption) {
        fill(bounds, Highlight);
        const std::string_view lines[] = { caption };
        TextRenderUtils::drawTextLines(lines, font, 0, 0, Ink, nullptr, TextAlignment::MiddleLeft, 0,
                                       nullptr, false, pixels.slice(bounds.x + 5, bounds.y, bounds.width - 10, bounds.height));
    };
    button(Confirm, edit ? "Save" : erase ? "Delete" : "Overwrite");
    button(Cancel, "Cancel");
}
