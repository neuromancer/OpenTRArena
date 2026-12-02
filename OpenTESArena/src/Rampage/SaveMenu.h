#pragma once

#include <string_view>

#include "SDL_keycode.h"
#include "SaveGame.h"

namespace Rampage
{
    class SaveMenu
    {
      public:
        enum class Mode { Load, Save, Delete };
        enum class Result { Stay, Back, Loaded };
        explicit SaveMenu(std::filesystem::path directory);
        void open(Mode mode);
        Result key(SDL_Keycode key, GameSession &game);
        Result click(Int2 point, GameSession &game);
        void scroll(int rows);
        void text(std::string_view input);
        void draw(Span2D<uint32_t> pixels) const;
        bool editing() const { return prompt == Prompt::Description; }
        unsigned revision = 0;

      private:
        enum class Prompt { Browse, Description, Overwrite, Delete };
        std::filesystem::path directory;
        FontDefinition font;
        std::vector<SaveSlot> slots;
        Mode mode = Mode::Load;
        Prompt prompt = Prompt::Browse;
        int selection = 0, first = 0;
        std::string description, status;
        bool selectText = false;

        int rowCount() const;
        const SaveSlot *selectedSlot() const;
        void select(int row);
        void refresh();
        Result accept(GameSession &game);
        Result cancel();
    };
}
