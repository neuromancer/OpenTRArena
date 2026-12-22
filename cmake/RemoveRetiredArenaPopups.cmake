# UiLibrary reads every .txt in data/ui. Older builds copied these contexts under
# their previous names, with callbacks that the modal definitions have replaced.
if(NOT IS_DIRECTORY "${SOURCE_UI_DIR}" OR NOT IS_DIRECTORY "${OUTPUT_UI_DIR}")
    return()
endif()

foreach(context IN ITEMS
    CharacterEquipment_DropItemModalPopUp CharacterEquipment_ItemDetailPopUp
    ChooseAttributes_InitialPopUp ChooseAttributes_PortraitPopUp
    ChooseAttributes_RemainingPointsPopUp ChooseAttributes_SaveRerollPopUp
    ChooseClassQuestions_InitialPopUp ChooseClassQuestions_SuggestedClassPopUp
    ChooseRace_InitialPopUp ChooseRace_ProvinceConfirmPopUp
    ChooseRace_ProvinceConfirmed1PopUp ChooseRace_ProvinceConfirmed2PopUp
    ChooseRace_ProvinceConfirmed3PopUp ChooseRace_ProvinceConfirmed4PopUp
    GameWorld_CampManualHoursModalPopUp GameWorld_CampModalPopUp
    GameWorld_ConversationListModalPopUp GameWorld_ConversationTopicsModalPopUp
    GameWorld_LootPopUp GameWorld_ShopkeeperBackgroundPopUp GameWorld_TextPopUp
    LevelUp_RemainingPointsPopUp LoadSave_PopUp
    ProvinceMap_DiseaseWarningPopUp ProvinceMap_SearchInputPopUp ProvinceMap_SearchResultsPopUp ProvinceMap_TextPopUp)
    set(filename "${context}.txt")
    if(NOT EXISTS "${SOURCE_UI_DIR}/${filename}")
        file(REMOVE "${OUTPUT_UI_DIR}/${filename}")
    endif()
endforeach()
