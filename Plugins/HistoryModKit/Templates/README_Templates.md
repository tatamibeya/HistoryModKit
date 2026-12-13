# DT_SpotList_Template.json

Copy to `Plugins/<YourMod>/ModFiles/Json/DT_SpotList.json` and write one row per Spot marker (RowName = the marker's SpotID).
Location / Transform / SpotType / ConnectionSpots are written from the markers by History MOD Kit > Export Marker Data to JSON; do not write them by hand.
The column set follows the game's DT_SpotList. SpotType values used by the game: Village, City, Fort (checked against the game's DT_SpotList, 2026-12-03). Per-spot MOD battlefield (spec change 2026-12-04): there is no BattlefieldID column. Write it into the row's existing `GeneralStringMap` (a string-to-string map, the same place the game uses for e.g. TavernGirlTexture / TavernGirlName):
`"GeneralStringMap": { "BattlefieldID": "<ModName>:<ID>" }` where `<ID>` is the `ID` the kit writes into `Battlefield.json`. Write "<ModPluginName>:<ID>". Without the key, the spot uses the battlefield for its battle type (Field / Spot / Village). Keep any other keys already in the map.

# SpotLooks_Template.json

Copy to `Plugins/<YourMod>/ModFiles/SpotLooks.json` (the packaged MOD gets it at its root). Replaces how spots look on the world map; only the looks change, the base game's collision, entry checks and mouse interaction stay.
Each entry has exactly one of `SpotID` (a DT_SpotList RowName) or `SpotType` (`Village`, `City`, `Fort`). `SpotID` wins over `SpotType`; between MODs the higher-priority one wins.
`Meshes`: each is `{ "Mesh": path, "Materials": [paths, optional], "Location", "Rotation", "Scale" }`, the same mesh format as SoldierLookTemplate.json. Path = a StaticMesh in your own MOD (`/<YourMod>/.../Name.Name`) or a .glb without bones, relative to the MOD root = your `ModFiles` folder (`Plugins/<YourMod>/ModFiles/Spots/Tower.glb` is written `"Spots/Tower.glb"`: no leading `/`, no MOD name). `Location` (cm), `Rotation` ([pitch, yaw, roll] degrees) and `Scale` are relative to the spot marker; omitted values are 0 / 0 / 1. The spot marker is the spot's entrance: make a mesh with its origin there and the buildings on its +X side, and leave `Location` out. The MOD meshes have no collision.

# SpotBox_Town.glb / SpotBox_Castle.glb / SpotBox_Village.glb

Reference boxes for modelling a spot (import into Blender; do not put them into a MOD). Origin = the spot marker = the entrance. `InnerBox`: the buildings go inside it, on the +X side (the base game bakes it as a hole into the navmesh). `Gate_Side`: the inner box's -X face, where the gate goes. `SpawnPoint`: armies come out here, 3 m in front of the entrance, 1 m up, facing -X. `OuterArea`: the plain ground around the spot. A castle also has `Holes` (its 9 wall boxes). Axes: UE X = Blender X, UE Y = Blender -Y, UE Z = Blender Z; 1 Blender unit = 1 m. Made by `Scripts/make_spot_boxes.py`.

# SoldierLookTemplate_Template.json

Copy to `Plugins/<ModName>/ModFiles/SoldierLookTemplate.json` (the packaged MOD gets it at its root; under `Json/` it is not read). One row per look template; `RowName` is the template name, shared by all MODs, so start it with your MOD name. A soldier type uses a template only when its row in the type table points to it (see the next template). Rows: `Looks` (`From`, `Parts`, `Male`/`Female`; parts: `Head Helmet Chest Pants Boots Hands Arms Cape Weapon Shield`, the head piece is `Helmet`, there is no `Hair`), `Horse`, `Creature`, `AttackSkill`, `Vehicle`. Every mesh is `{ "Mesh": path, "Materials": [paths, optional] }`; every animation is `{ "Anim": path, "Rate", "Start", "Duration" }`. `AttackSkill` is the name of a base game attack skill (e.g. `"ArrowAttack"`; the list is Config/HistoryModKit/AttackSkills.json). A `.glb` path (relative to the MOD folder) is allowed only for `Looks` part meshes (`Weapon` / `Shield` without bones) and `Vehicle.Mesh` (no bones). Weapons and shields have no bones (Static Mesh or a .glb without an armature). Details: README_ja.md 6.

# DT_SoldierTypeList_LookOverride_Template.json

Copy the rows you need into `Plugins/<ModName>/ModFiles/Json/DT_SoldierTypeList.json`. Each row names a soldier type by its `RowName` and puts the template name in `GeneralStringMap` under `SoldierLookOverride`. Types without the key keep the base look.

# UnitLookTemplate_Template.json

Copy to `Plugins/<ModName>/ModFiles/UnitLookTemplate.json` (MOD root). One row per face; `RowName` is the face texture's name with a trailing `_T_CMP_<n>` / `_T_Portrait_<n>` removed (see the face list in the MOD guide). Rows: `Hair` and `Parts`. `Hair` is the one thing worn on the head (hair and hood together): `Mesh` is a .glb skinned to the History body bones or this MOD's Skeletal Mesh on those bones (worn like a helmet, in place of the base hair), `Meshes/Empty.glb` for no hair or hood (copy `Empty.glb` below into `ModFiles/Meshes/`), or a base game hair name such as `SM_Hair_F_01`; `Color` "#RRGGBB" works only with the base game hair (a hair name, or no `Mesh`). A Static Mesh or a .glb without bones cannot be used. `Parts`: `Head Chest Pants Boots Cape Hands Arms Weapon Shield` (Head = head and neck; no Helmet: headwear goes in Hair). Applies to the person on the world map and on the battlefield. Details: README_ja.md 6.

# Empty.glb / EmptyStatic.glb

Copy `Empty.glb` to `Plugins/<ModName>/ModFiles/Meshes/Empty.glb` and write `"Hair": {"Mesh": "Meshes/Empty.glb"}` to take the hair and hood away. It is skinned to the History body bones and has one 0.5 mm triangle; a .glb with no mesh at all is refused by the game (the whole MOD is not loaded). `EmptyStatic.glb` (no bones, one triangle) is the same for a slot that takes a .glb without bones (`Weapon`, `Shield`): copy it to `ModFiles/Meshes/` to show nothing there.

# HistoryBody_Reference.glb

The skeleton humanoid parts are made on (bones only, no mesh): the UE4 mannequin's bone names and parents with the game body's
(SKEL_CC_Male) bone positions and rotations, plus `breast_l`, `breast_r` (parent `spine_03`) and `belly` (parent `spine_01`): 71 bones.
Import it in Blender, skin your part to it (use only the bones you need, names and parents unchanged), and export a .glb with the
armature. Axes as UE's own glTF / FBX: UE X = Blender X, UE Y = Blender -Y, UE Z = Blender Z. Do not put this file itself in a MOD
(it has no mesh; the game refuses a .glb without a mesh).
