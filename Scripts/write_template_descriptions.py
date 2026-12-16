# Addendum 38 (maintainer): describe the three battlefield templates as they are now, for the "still the unedited template" warning.
# Run this every time a battlefield template changes, with a NEW version name, and commit the new folder. Keep the old folders:
# MODs made from an older published template are then still recognised. An existing file is never overwritten.
#   Tools/RunKitEditor.ps1 -Script <kit>/Scripts/write_template_descriptions.py -Log tpl -Env @{KITTEMPLATE_VERSION="0.2_20270101"}
# Writes Plugins/HistoryModKit/Config/Templates/<version>/BF_Template_*.txt. The newest version has the last name in sort order.
import os
import unreal

lib = unreal.HistoryModKitLibrary
version = os.environ.get("KITTEMPLATE_VERSION", "")
for name in ("BF_Template_Field", "BF_Template_Spot", "BF_Template_Village"):
    path = "/HistoryModKit/Templates/" + name
    before = lib.describe_template_difference(path)
    if before == "":
        unreal.log("KITTPL %s is already described: nothing to write" % name)
        continue
    f = lib.write_template_description(path, version) if version else ""
    after = lib.describe_template_difference(path)
    unreal.log("KITTPL %s written=%s check=%s" % (name, f or "(no: set KITTEMPLATE_VERSION to a new name)", after or "OK"))
if os.environ.get("HISTORYKIT_QUIT") == "1":
    unreal.SystemLibrary.quit_editor()
