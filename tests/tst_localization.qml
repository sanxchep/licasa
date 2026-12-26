import QtQuick
import QtTest
import "../qml"

Item {
    id: scene
    width: 640
    height: 600

    Component {
        id: drawerComponent
        FullscreenSideMenu {
            width: scene.width
            height: scene.height
            fullscreen: false
            smoothMotionEnabled: false
            languageManager: testLanguageManager
        }
    }

    TestCase {
        name: "Localization"
        when: windowShown

        function init() {
            verify(testLanguageManager.selectLanguage("en"))
        }

        function cleanup() {
            verify(testLanguageManager.selectLanguage("en"))
        }

        function openDrawer(width) {
            const drawer = createTemporaryObject(drawerComponent, scene, {width: width})
            verify(drawer)
            compare(findChild(drawer, "settingsContent").item, null)
            drawer.panelOpen = true
            verify(findChild(drawer, "settingsContent").item)
            return drawer
        }

        function test_languageSettingUsesRealCatalogAndAccessibleAnnotations() {
            const drawer = openDrawer(640)
            const choice = findChild(drawer, "languageChoice")
            const error = findChild(drawer, "languageSettingError")
            verify(choice)
            compare(findChild(drawer, "languageSettingAnnotation"), null)
            verify(!error.visible)
            compare(choice.currentValue, "en")
            compare(choice.Accessible.name, "Language")
            verify(choice.Accessible.description.indexOf("immediately") >= 0)
            verify(testLanguageManager.selectLanguage("sv"))
            compare(choice.currentValue, "sv")
            compare(choice.Accessible.name, "Språk")
            compare(choice.displayText, "Svenska")
            verify(choice.Accessible.description.indexOf("direkt") >= 0)
            verify(!error.visible)
            verify(testLanguageManager.selectLanguage("system"))
            compare(choice.currentValue, "system")
            compare(choice.displayText, "System default")
        }

        function test_exportCloseFeedbackUsesSwedishCatalog() {
            verify(testLanguageManager.selectLanguage("sv"))
            const messages = [
                ["Export status", "Exportstatus"],
                ["Save and export status", "Status för sparande och export"],
                ["Save or export in progress", "Sparande eller export pågår"],
                ["Save and export results", "Resultat av sparande och export"],
                ["Wait for the save or export to finish, or cancel it, before closing the image window.",
                 "Vänta tills sparandet eller exporten är klar, eller avbryt, innan du stänger bildfönstret."],
                ["Work finished. Review the results below, then close this message.",
                 "Arbetet är klart. Granska resultaten nedan och stäng sedan meddelandet."],
                ["Saving frame…", "Sparar bildruta…"],
                ["Saving image…", "Sparar bild…"],
                ["Export in progress", "Export pågår"],
                ["Export results", "Exportresultat"],
                ["Wait for the export to finish, or cancel it, before closing the image window.",
                 "Vänta tills exporten är klar, eller avbryt den, innan du stänger bildfönstret."],
                ["Exports finished. Review the results below, then close this message.",
                 "Exporterna är klara. Granska resultaten nedan och stäng sedan meddelandet."],
                ["Exporting Motion Photo…", "Exporterar Motion Photo…"],
                ["Exporting animation…", "Exporterar animering…"],
                ["Cancel export", "Avbryt export"],
                ["Cancel both", "Avbryt båda"],
                ["Cancel save", "Avbryt sparandet"],
                ["Close", "Stäng"]
            ]
            for (const message of messages)
                compare(qsTranslate("ExportStatusWindow", message[0]), message[1])
        }

        function test_keyboardSelectionAndEscapeKeepDrawerState() {
            const drawer = openDrawer(640)
            const choice = findChild(drawer, "languageChoice")
            drawer.maximumImageMemoryMiB = 4096
            const contents = findChild(drawer, "settingsContent").item
            choice.forceActiveFocus()
            keyClick(Qt.Key_Space)
            tryCompare(choice.popup, "visible", true)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(testLanguageManager.selectedLanguage, "sv")
            compare(choice.currentValue, "sv")
            compare(drawer.panelOpen, true)
            compare(drawer.maximumImageMemoryMiB, 4096)
            compare(findChild(drawer, "settingsContent").item, contents)
            verify(choice.activeFocus)
            keyClick(Qt.Key_Space)
            tryCompare(choice.popup, "visible", true)
            keyClick(Qt.Key_Escape)
            tryCompare(choice.popup, "visible", false)
            compare(drawer.panelOpen, true)
            verify(choice.activeFocus)
        }

        function test_languageSettingFitsNarrowDrawerWithoutSubtitle() {
            const drawer = openDrawer(320)
            const choice = findChild(drawer, "languageChoice")
            const title = findChild(drawer, "languageSettingTitle")
            verify(testLanguageManager.selectLanguage("sv"))
            compare(findChild(drawer, "languageSettingAnnotation"), null)
            verify(choice.y >= title.y + title.height)
            verify(choice.width <= findChild(drawer, "settingsPanel").width)
            verify(choice.height >= 40)
            verify(choice.visible)
        }

        function test_gnomeOpacityExplanationFitsSwedishDrawer() {
            const drawer = openDrawer(320)
            drawer.gnomeWayland = true
            drawer.fullscreenOpacityEditable = false
            verify(testLanguageManager.selectLanguage("sv"))
            const toggle = findChild(drawer, "gnomeTopBarRow")
            const row = findChild(drawer, "fullscreenBackgroundOpacityRow")
            compare(toggle.Accessible.name, "Visa GNOMEs överkantspanel")
            const explanation = findChild(row, "valueRowSubtitle")
            const controls = findChild(row, "valueRowControls")
            verify(explanation.text.indexOf("överkantspanel") >= 0)
            verify(explanation.y + explanation.height < controls.y)
        }

        function test_languageFailureRemainsVisibleAndAccessible() {
            const drawer = openDrawer(320)
            const choice = findChild(drawer, "languageChoice")
            const error = findChild(drawer, "languageSettingError")
            verify(!testLanguageManager.selectLanguage("not-offered"))
            verify(error.visible)
            verify(error.text.length > 0)
            verify(choice.Accessible.description.indexOf(error.text) >= 0)
            compare(choice.currentValue, "en")
            verify(testLanguageManager.selectLanguage("en"))
            verify(!error.visible)
        }
    }
}
