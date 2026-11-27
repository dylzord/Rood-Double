#include "Menu/QuitGame.h"

#include <stddef.h>
#include <string.h>

#include "Core/Text/TextCode.h"
#include "Input/Controller.h"
#include "Menu/Framework/Framework.h"
#include "Menu/Framework/MenuItems.h"
#include "Menu/Framework/TextBoxes.h"
#include "Menu/TextBox.h"
#include "Platform/Quit.h"

static int choice_state;
static int selection;
static char saved_cursor[2];

// Legacy menu construction copies the entire fixed-size name/description.
static void Encode(char* output, size_t capacity, const char* text) {
  memset(output, Core_TextCode_Terminator, capacity);
  for (size_t i = 0; text[i] && i + 1 < capacity; ++i) {
    unsigned char character = (unsigned char)text[i];
    output[i] =
        (char)(character >= 'A' && character <= 'Z'   ? character - 'A' + 10
               : character >= 'a' && character <= 'z' ? character - 'a' + 36
                                                      : Core_TextCode_Space);
  }
}

void Menu_QuitGameOption(char* strings[2], int* row_type) {
  static char name[26], description[92];
  Encode(name, sizeof name, "QUIT GAME");
  Encode(description, sizeof description, "Close the game without saving");
  strings[0] = name;
  strings[1] = description;
  *row_type = 0;
}

int Menu_UpdateQuitGameChoice(int init) {
  // Reuse the vibration chooser's valid cursor slot temporarily. A native
  // extra slot would overlap container state in the original packed record.
  char* cursor = (char*)&Menu_Framework_menuMemory + 0x4E * 2;
  if (init) {
    choice_state = 0;
    selection = 0;
    return 0;
  }
  switch (choice_state) {
    case 0: {
      if (!Menu_Framework_AreMenuRowsIdle()) return 0;
      static char no[26], yes[26], warning[92];
      Encode(no, sizeof no, "No, keep playing");
      Encode(yes, sizeof yes, "Yes, quit game");
      Encode(warning, sizeof warning, "Unsaved progress will be lost");
      char* strings[] = {no, warning, yes, warning};
      int row_types[] = {0, 0};
      memcpy(saved_cursor, cursor, sizeof saved_cursor);
      const int memory = Input_settings.cursorMemory;
      Input_settings.cursorMemory = 0;
      Menu_Framework_CreateMenuRows(2, 0x24E, strings, row_types);
      Input_settings.cursorMemory = memory;
      Menu_InitInformationTextBox(Menu_InformationBoxHeader_Caution);
      Menu_textBoxes[7].state = 11;
      choice_state = 1;
      break;
    }
    case 1:
      selection = Menu_Framework_GetSelectedRow() + 1;
      if (!selection) break;
      memcpy(cursor, saved_cursor, sizeof saved_cursor);
      if (selection == -2) {
        Menu_Framework_ClearMenuExcept(Menu_Framework_MenuItemId_None);
        Menu_Framework_DismissInformationBox();
        Menu_Framework_SetCommandLabel(Menu_Framework_MenuCommand_None);
      } else {
        Menu_Framework_ClearMenuExcept(7);
        Menu_Framework_InitializeInformationBox();
      }
      choice_state = 2;
      break;
    case 2:
      if (!Menu_Framework_AreMenuRowsIdle()) break;
      if (selection == 2) Platform_RequestQuit();
      choice_state = 3;
      return selection;
    case 3:
      return selection;
  }
  return 0;
}
