class AndroidPortViewportClient extends UTGameViewportClient
    dependson(UTUIFrontEnd_SettingsVideoAdvanced);

var transient UTUIFrontEnd_SettingsPanels PortPanels;
var transient UTUITabPage_Options PortPage;
var transient AndroidPortDataStore PortStore;
var transient AndroidPortValueStore PortValueStore;
var transient AndroidPortMenuScale PortMenuScale;
var transient float NextPanelCheck;
var transient bool PortPageReady;
var transient UTUIFrontEnd_SettingsVideoAdvanced PortAdvancedScene;

// Read by the host through reflected IntProperty metadata on this viewport.
// Mode: 0 no controller/loading, 1 gameplay (including respawn), 2 capturing UI.
var transient int PortInputMode;
var transient int PortInputEpoch;
var transient int PortVehicleProfile;
// Native text editor mailbox; only the viewport Tick calls the original editbox API.
var transient int PortTextCommand, PortTextFlags, PortTextEpoch;
var transient UIEditBox PortTextTarget;
var transient string PortTextValue, PortTextInput;
// Host swaps guest-owned FStrings; publishing the command last makes this a one-shot request.
var transient Object PortProfileSubsystem;
var transient string PortProfileName;
var transient int PortProfileCommand;
// Host mailbox: 1 opens Android settings, 2 hides controls, 3 shows them.
// Script acknowledges receipt with zero; no config persistence is involved.
var transient int PortMenuRequest;
var transient bool PortMenuPending;
var transient float NextMenuCheck;
var transient string PortRequestedPanelPath;
var transient bool PortStartupLoginHandled;
var transient bool PortStartupCDKeyHandled;
var transient UIObject PortScrollTarget;
// -8..8 rows, or a pointer request: 64 begins pointing (each Tick the row
// under the cursor is highlighted), 65 taps the option row under the cursor.
var transient int PortScrollSteps;
// Weapon bar for the touch layer, read by the host without an input reset:
// bits 0-9 HUD slots in use, 10-13 the selected slot, 14 the bar is shown,
// 15 the HUD draws its minimap (UTHUD bHasMap and bShowMap).
var transient int PortWeaponSlots;
// Host mailbox, (phase << 8) | (slot + 1): 1 preview the slot, 2 switch to it.
var transient int PortWeaponRequest;
// The weapon whose card the original bar enlarges during a touch preview. The
// host shows it as PendingWeapon only inside the original DrawGameHUD call.
var transient Weapon PortWeaponPreview;
// Vehicle details which keep the input context: 1 Jump deploys/undeploys,
// 2 deployed, 4 a gunner seat passing Jump on, 8 look steering, 16 its
// stick deflection throttle, 32 moving backwards, 64 board/translocator,
// 128 multiple seats, bits 8-12 seats this player can switch to.
// 8192 Scorpion driver: axial steering dead zone prevents slight stick drift locking its wheels.
// 16384 the original weapon is in its firing state, including after a fire button was released.
var transient int PortVehicleFlags;
var transient int PortMuteGamepad;
// Counts attempts to enable OpenAL (AAudio / EAX) where the launcher says this Android lacks it
// (AndroidPortDataStore.OpenALAvailable). The host reads it like the fields above and shows the
// Android message; the option itself stays off.
var transient int PortOpenALRequest;
// Console look steering (UTVehicle.SetInputs for UTVC_Simple): the steering
// toward the view and the vehicle's own reverse threshold and stick scale.
var transient float PortSteer;
var transient float PortSteerReverse;
var transient float PortSteerScale;
// Real time of the last list step made by a finger held beyond the list.
var transient float PortEdgeTime;
// A finger points at PortScrollTarget (request 64) until the host retires the
// gesture; the cursor it last saw, so rows follow only real movement.
var transient bool PortHovering;
var transient int PortHoverX, PortHoverY;
// The list a finger drags (request 64): where the finger began in the list's
// own pixels, the first visible row, the selection and the row under the
// finger then. The view follows the finger; the selection stays.
var transient UIObject PortDragTarget;
var transient float PortDragX, PortDragY;
var transient int PortDragTop, PortDragIndex, PortDragRow;
var transient bool PortDragMoved;
var transient bool PortDragSlider;
var transient float PortLastTapTime;
// An option list whose view a drag moved away from its focused option: the
// focused row keeps its lit label and the selection bar waits for the view.
var transient UTUIOptionList PortScrolledOptions;
var transient int PortOptionFocused;
var transient UTUIOptionList PortOffsetOptions;
struct PortFocusOffset
{
    var UIObject Widget;
    var vector Offset;
};
var transient array<PortFocusOffset> PortFocusOffsets;
struct PortCommandColumn
{
    var float Left, Top, Width, RowHeight;
    var int Column, Count;
};
var transient UTDrawCommandPanel PortCommandPanel;
var transient array<PortCommandColumn> PortCommandColumns;
var transient int PortCommandPress;
// Checks of the shown settings page until its combo texts are refreshed (2).
var transient int PortComboWait;
// A press beside the settings tabs, on the tab it is nearest to; -1 none.
var transient int PortTabPress;
var transient UTUIButtonBarButton PortButtonPress;
var transient UIComboBox PortComboPress;
var transient bool PortTabsHooked;
// The mouse cursor drawn transparent, the skin it came from and its style.
var transient UITexture PortHiddenCursor;
var transient UISkin PortCursorSkin;
var transient UIStyle_Image PortCursorStyle;
// Paths do not keep an old world's objects alive through a map change.
var transient string PortWorldPath;
var transient string PortControllerPath;
var transient string PortPawnPath;
var transient string PortInputScenePath;
var transient float PortWorldSeconds;
var transient bool PortPawnAlive;

static function int ClassifyPortVehicle(class<Pawn> PawnClass)
{
    if (PawnClass == None)
        return 0;
    // Hover vehicles also include aircraft, so classify the board explicitly.
    if (ClassIsChildOf(PawnClass, class'UTVehicle_Hoverboard'))
        return 3;
    if (ClassIsChildOf(PawnClass, class'UTWeaponPawn')
        || ClassIsChildOf(PawnClass, class'UTVehicle_TrackTurretBase'))
        return 4;
    if (ClassIsChildOf(PawnClass, class'UTAirVehicle'))
        return 2;
    if (ClassIsChildOf(PawnClass, class'Vehicle'))
        return 1;
    return 0;
}

function PublishPortInputContext(WorldInfo CurrentWorld, PlayerController CurrentController,
    Pawn CurrentPawn, UIScene CurrentScene, bool bCapturingUI)
{
    local int Mode, Profile;
    local bool bAlive;
    local string WorldPath, ControllerPath, PawnPath, ScenePath;
    local float WorldSeconds;
    bAlive = CurrentPawn != None && !CurrentPawn.bDeleteMe && CurrentPawn.Health > 0;
    if (CurrentWorld != None)
    {
        WorldPath = PathName(CurrentWorld);
        WorldSeconds = CurrentWorld.TimeSeconds;
    }
    if (CurrentController != None)
        ControllerPath = PathName(CurrentController);
    if (CurrentPawn != None)
        PawnPath = PathName(CurrentPawn);
    if (CurrentScene != None)
        ScenePath = PathName(CurrentScene);
    if (bCapturingUI)
        Mode = 2;
    // Keep Fire/Start available for the original game's respawn handling.
    else if (CurrentController != None && !CurrentController.bDeleteMe)
        Mode = 1;
    if (bAlive)
        Profile = ClassifyPortVehicle(CurrentPawn.Class);
    if (WorldPath != PortWorldPath || ControllerPath != PortControllerPath
        || PawnPath != PortPawnPath || ScenePath != PortInputScenePath
        || Mode != PortInputMode || Profile != PortVehicleProfile || bAlive != PortPawnAlive)
    {
        // Publish the snapshot before its revision. The host reads under VM ownership.
        PortWorldPath = WorldPath;
        PortControllerPath = ControllerPath;
        PortPawnPath = PawnPath;
        PortInputScenePath = ScenePath;
        PortPawnAlive = bAlive;
        PortInputMode = Mode;
        PortVehicleProfile = Profile;
        PortInputEpoch = PortInputEpoch == 2147483647 ? 1 : PortInputEpoch + 1;
    }
    else if (WorldSeconds < PortWorldSeconds)
    {
        // Reloading the same map may reuse object paths but restarts world time.
        PortInputEpoch = PortInputEpoch == 2147483647 ? 1 : PortInputEpoch + 1;
    }
    PortWorldSeconds = WorldSeconds;
}

function UpdatePortInputContext()
{
    local WorldInfo CurrentWorld;
    local PlayerController CurrentController;
    local Pawn CurrentPawn;
    local UIScene CurrentScene;
    local bool bCapturingUI;
    local name ConsoleState;
    local int PreviousEpoch, VibrationSetting, VibrationValue;
    local OnlineProfileSettings Profile;
    PreviousEpoch = PortInputEpoch;
    CurrentWorld = GetCurrentWorldInfo();
    if (GamePlayers.Length > 0 && GamePlayers[0] != None)
    {
        CurrentController = GamePlayers[0].Actor;
        if (CurrentController != None && !CurrentController.bDeleteMe)
            CurrentPawn = CurrentController.Pawn;
    }
    PortMuteGamepad = 0;
    if (CurrentController != None && CurrentController.OnlinePlayerData != None
        && CurrentController.OnlinePlayerData.ProfileProvider != None)
    {
        Profile = CurrentController.OnlinePlayerData.ProfileProvider.Profile;
        if (Profile != None && Profile.GetProfileSettingId('ControllerVibration', VibrationSetting)
            && Profile.GetProfileSettingValueId(VibrationSetting, VibrationValue) && VibrationValue == 0)
            PortMuteGamepad = 1;
    }
    if (UIController != None && UIController.SceneClient != None)
    {
        // UISceneClient's native-only SCENEFILTER_InputProcessorOnly is 0x2.
        // A non-interactive HUD scene must not hide gameplay controls.
        bCapturingUI = UIController.SceneClient.IsUIActive(2);
        if (bCapturingUI)
            CurrentScene = UIController.SceneClient.GetActiveScene();
    }
    // The original text console can capture input without an active UIScene.
    if (ViewportConsole != None)
    {
        ConsoleState = ViewportConsole.GetStateName();
        if (ConsoleState == 'Open' || ConsoleState == 'Typing')
            bCapturingUI = true;
    }
    PublishPortInputContext(CurrentWorld, CurrentController, CurrentPawn, CurrentScene, bCapturingUI);
    if (PreviousEpoch != PortInputEpoch)
    {
        PortScrollSteps = 0;
        PortScrollTarget = None;
        PortHovering = false;
        PortDragTarget = None;
        PortScrolledOptions = None;
        PortTabPress = -1;
        PortButtonPress = None;
        PortComboPress = None;
        PortCommandPress = 0;
        PortWeaponRequest = 0;
        PortWeaponPreview = None;
    }
    UpdatePortWeaponBar(CurrentController, CurrentPawn);
    HandlePortWeaponRequest(CurrentPawn);
    UpdatePortVehicle(CurrentPawn);
}

/** The weapon the original bar shows: pending, else held. */
static function UTWeapon PortSelectedWeapon(Pawn P)
{
    if (P == None || P.InvManager == None)
        return None;
    if (UTWeapon(P.InvManager.PendingWeapon) != None)
        return UTWeapon(P.InvManager.PendingWeapon);
    return UTWeapon(P.Weapon);
}

/** The weapon in a bar slot: like the original, the selected one, else the last of its group. */
static function UTWeapon PortWeaponInSlot(Pawn P, int Slot)
{
    local UTWeapon W, Found;
    if (P == None || P.InvManager == None || Slot < 0 || Slot > 9)
        return None;
    W = PortSelectedWeapon(P);
    if (W != None && W.InventoryGroup == Slot + 1)
        return W;
    foreach P.InvManager.InventoryActors(class'UTWeapon', W)
    {
        if (W.InventoryGroup == Slot + 1)
            Found = W;
    }
    return Found;
}

/** Mirrors the original native DisplayWeaponBar's visibility and slots. */
function UpdatePortWeaponBar(PlayerController CurrentController, Pawn CurrentPawn)
{
    local UTHUD Hud;
    local UTWeapon W, Selected;
    local int Slots, Count, Slot, Map;
    if (CurrentController != None)
        Hud = UTHUD(CurrentController.myHUD);
    if (Hud != None && PortStore != None && PortStore.Settings != None)
        Hud.WeaponBarScale = Hud.default.WeaponBarScale * FClamp(PortStore.Settings.weaponBarScale, 0.5, 1.0);
    if (Hud != None && Hud.bHasMap && Hud.bShowMap)
        Map = 1 << 15;
    if (PortInputMode == 1 && Hud != None && Hud.bShowHUD && Hud.bShowWeaponBar && CurrentPawn != None
        && Vehicle(CurrentPawn) == None && CurrentPawn.Health > 0 && CurrentPawn.InvManager != None
        && CurrentPawn.Weapon != None)
    {
        foreach CurrentPawn.InvManager.InventoryActors(class'UTWeapon', W)
        {
            if (W.InventoryGroup > 0 && W.InventoryGroup < 11)
            {
                Slots = Slots | (1 << (W.InventoryGroup - 1));
                ++Count;
            }
        }
        Selected = PortSelectedWeapon(CurrentPawn);
    }
    // The original draws nothing for fewer than two weapons.
    if (Count < 2 || Selected == None)
    {
        PortWeaponSlots = Map;
        PortWeaponPreview = None;
        return;
    }
    Slot = Clamp(Selected.InventoryGroup - 1, 0, 9);
    PortWeaponSlots = Slots | (1 << Slot) | (Slot << 10) | (1 << 14) | Map;
    if (PortWeaponPreview != None && (PortWeaponPreview.bDeleteMe
        || PortWeaponPreview.InvManager != CurrentPawn.InvManager || PortWeaponPreview == Selected))
        PortWeaponPreview = None;
}

/** A touch swipe previews a slot; its release switches through the original inventory. */
function HandlePortWeaponRequest(Pawn CurrentPawn)
{
    local int Request, Slot;
    local UTWeapon Target, Selected;
    local UTInventoryManager Inventory;
    Request = PortWeaponRequest;
    if (Request == 0)
        return;
    PortWeaponRequest = 0;
    Slot = (Request & 255) - 1;
    if ((PortWeaponSlots & (1 << 14)) == 0 || Slot < 0 || Slot > 9 || (PortWeaponSlots & (1 << Slot)) == 0
        || (Request >> 8) < 1 || (Request >> 8) > 2)
    {
        PortWeaponPreview = None;
        return;
    }
    Inventory = UTInventoryManager(CurrentPawn.InvManager);
    Selected = PortSelectedWeapon(CurrentPawn);
    Target = PortWeaponInSlot(CurrentPawn, Slot);
    if (Inventory == None || Target == None || Target.bDeleteMe)
    {
        PortWeaponPreview = None;
        return;
    }
    if ((Request >> 8) == 1)
    {
        if (Target == Selected)
            PortWeaponPreview = None;
        else
            PortWeaponPreview = Target;
        return;
    }
    PortWeaponPreview = None;
    if (Target != Selected)
        Inventory.SetCurrentWeapon(Target);
}

/** Available seat keys; the server remains authoritative if occupancy changes before the tap. */
static function int PortSeatFlags(UTVehicle V, PlayerController PC, int CurrentSeat, bool bClient)
{
    local int Index, Flags;
    local UTVehicle_SPMA Artillery;
    local Controller Occupant;
    local PlayerReplicationInfo SeatPRI;
    if (V == None || PC == None || V.Seats.Length < 2 || CurrentSeat < 0 || CurrentSeat >= V.Seats.Length)
        return 0;
    Flags = 128;
    Artillery = UTVehicle_SPMA(V);
    for (Index = 0; Index < Min(5, V.Seats.Length); ++Index)
    {
        if (Index == CurrentSeat)
            continue;
        // The mobile SPMA driver cannot switch to its artillery seat until deployment.
        if (Artillery != None && CurrentSeat == 0 && Artillery.DeployedState != EDS_Deployed
            && Artillery.DeployedState != EDS_Deploying)
            continue;
        if (!bClient)
        {
            Occupant = V.GetControllerForSeatIndex(Index);
            if (Occupant == None || V.HasPriority(PC, Occupant))
                Flags = Flags | (1 << (8 + Index));
        }
        else
        {
            SeatPRI = V.Seats[Index].SeatPawn != None ? V.Seats[Index].SeatPawn.PlayerReplicationInfo : None;
            if ((V.SeatMask & (1 << Index)) == 0 || (SeatPRI != None && SeatPRI.bBot))
                Flags = Flags | (1 << (8 + Index));
        }
    }
    return Flags;
}

/** Deployment, gunner Jump and the console's look steering for the touch stick. */
function UpdatePortVehicle(Pawn CurrentPawn)
{
    local UTWeaponPawn Seat;
    local UTVehicle V;
    local UTVehicle_Deployable Deployable;
    local rotator VehicleRot, SteerRot;
    local vector AngVel;
    local float Delta, Steer;
    local int Flags;
    local UTPlayerController PC;
    local UTPawn P;
    local array<UIObject> CommandWidgets;
    local int Index;
    if (PortInputMode == 1 && CurrentPawn != None && CurrentPawn.Health > 0)
    {
        Seat = UTWeaponPawn(CurrentPawn);
        if (Seat != None)
            V = Seat.MyVehicle;
        else
            V = UTVehicle(CurrentPawn);
    }
    Deployable = UTVehicle_Deployable(V);
    P = UTPawn(CurrentPawn);
    if (P != None && P.Health > 0 && (P.bHasHoverboard || P.FindInventoryType(class'UTWeap_Translocator') != None))
        Flags = Flags | 64;
    if (GamePlayers.Length > 0 && GamePlayers[0] != None)
        PC = UTPlayerController(GamePlayers[0].Actor);
    if (V != None)
        Flags = Flags | PortSeatFlags(V, PC, Seat != None ? Seat.MySeatIndex : 0, V.WorldInfo.NetMode == NM_Client);
    if (Seat == None && UTVehicle_Scorpion(V) != None)
        Flags = Flags | 8192;
    if (PC != None && PC.CommandMenu != None)
    {
        PC.CommandMenu.bDisplayCursor = true;
        PC.CommandMenu.OnPreRenderCallback = PortCommandCursor;
        if (PortCommandPanel == None || PortCommandPanel.GetScene() != PC.CommandMenu)
        {
            CommandWidgets = PC.CommandMenu.GetChildren(true);
            for (Index = 0; Index < CommandWidgets.Length; ++Index)
                if (UTDrawCommandPanel(CommandWidgets[Index]) != None)
                {
                    PortCommandPanel = UTDrawCommandPanel(CommandWidgets[Index]);
                    PortCommandPanel.DrawDelegate = PortCommandDraw;
                    break;
                }
        }
    }
    else
    {
        PortCommandPanel = None;
        PortCommandColumns.Length = 0;
        PortCommandPress = 0;
    }
    // UTVehicle_Deployable.DoJump toggles; UTWeaponPawn.DoJump forwards only with bAcceptTurretJump.
    if (Deployable != None && (Seat == None || V.bAcceptTurretJump))
        Flags = Flags | 1;
    if (Deployable != None && Deployable.DeployActivated())
        Flags = Flags | 2;
    if (Seat != None && V != None && V.bAcceptTurretJump)
        Flags = Flags | 4;
    // Scorpion's PC driver needs direct stick steering; look feedback can hold its wheels at full lock.
    if (Seat == None && V != None && UTVehicle_Scorpion(V) == None && V.bLookSteerOnSimpleControls && PlayerController(V.Controller) != None
        && (Deployable == None || !Deployable.DeployActivated()))
    {
        // The original console branch of UTVehicle.SetInputs, with the view
        // yaw its vehicle simulation copies into DriverViewYaw.
        VehicleRot.Yaw = V.Rotation.Yaw;
        SteerRot.Yaw = V.Controller.Rotation.Yaw;
        Delta = FindDeltaAngle(GetHeadingAngle(vector(SteerRot)), GetHeadingAngle(vector(VehicleRot)));
        if (Delta > V.LookSteerDeadZone)
            Steer = FMin((Delta - V.LookSteerDeadZone) * V.LookSteerSensitivity, 1.0);
        else if (Delta < -V.LookSteerDeadZone)
            Steer = FMax((Delta + V.LookSteerDeadZone) * V.LookSteerSensitivity, -1.0);
        if (V.Mesh != None && V.Mesh.BodyInstance != None)
        {
            AngVel = V.Mesh.BodyInstance.GetUnrealWorldAngularVelocity();
            Steer = FClamp(Steer + AngVel.Z * V.LookSteerDamping, -1.0, 1.0);
        }
        PortSteer = Steer;
        PortSteerReverse = V.DeflectionReverseThresh;
        PortSteerScale = V.ConsoleSteerScale;
        Flags = Flags | 8;
        if (V.bStickDeflectionThrottle)
            Flags = Flags | 16;
        if (V.ForwardVel < 0.0)
            Flags = Flags | 32;
    }
    // The gyroscope's sniper mode: a zoomed scope or a steered Redeemer missile.
    // 16|32 without 8: the host and the touch layer read those two only together
    // with look steering (8), so older layers ignore the combination.
    if ((Flags & 8) == 0 && PortInputMode == 1 && PortScoped(CurrentPawn))
        Flags = Flags | 48;
    if (PortInputMode == 1 && CurrentPawn != None && CurrentPawn.Health > 0
        && CurrentPawn.Weapon != None && CurrentPawn.Weapon.IsFiring())
        Flags = Flags | 16384;
    PortVehicleFlags = Flags;
}

function PortCommandCursor()
{
    local UTPlayerController PC;
    if (GamePlayers.Length > 0 && GamePlayers[0] != None)
        PC = UTPlayerController(GamePlayers[0].Actor);
    if (PC != None && PC.CommandMenu != None)
        PC.CommandMenu.bDisplayCursor = true;
}

/** Record the original canvas lists while their font, clipping and panel origin are valid. */
function float PortCommandBounds(Canvas C, int Column, float X)
{
    local int Index, Count, At;
    local float W, H, Width, Height, Gap;
    local string Caption;
    Count = Min(10, PortCommandPanel.MyLists[Column].Values.Length - PortCommandPanel.MyLists[Column].Top);
    if (Count <= 0)
        return 0;
    for (Index = 0; Index < Count; ++Index)
    {
        Caption = string(Index + 1) $ ". " $ PortCommandPanel.MyLists[Column].Values[PortCommandPanel.MyLists[Column].Top + Index].Caption;
        C.StrLen(Caption, W, H);
        Width = FMax(Width, W);
        Height += H;
    }
    if (H <= 0 || Width <= 0)
        return 0;
    At = PortCommandColumns.Length;
    PortCommandColumns.Length = At + 1;
    PortCommandColumns[At].Left = X + (PortCommandPanel.bUseFullViewport ? 0.0 : PortCommandPanel.pLeft);
    PortCommandColumns[At].Top = (C.ClipY - Height) * 0.5 + (PortCommandPanel.bUseFullViewport ? 0.0 : PortCommandPanel.pTop);
    PortCommandColumns[At].Width = Width;
    PortCommandColumns[At].RowHeight = H;
    PortCommandColumns[At].Column = Column;
    PortCommandColumns[At].Count = Count;
    C.StrLen("WW", Gap, H);
    return Width + Gap;
}

function bool PortCommandDraw(Canvas C)
{
    local float X;
    PortCommandColumns.Length = 0;
    if (PortCommandPanel == None || C == None)
        return false;
    PortCommandPanel.Canvas = C;
    PortCommandPanel.DrawPanel();
    if (PortCommandPanel == None || PortCommandPanel.TransitionTimer > 0 || PortCommandPanel.MyPawn() == None)
        return true;
    X = C.ClipX * 0.02;
    X += PortCommandBounds(C, PortCommandPanel.FocusedList, X);
    if (PortCommandPanel.FocusedList < 1 || PortCommandPanel.NeedsPRIList())
        PortCommandBounds(C, PortCommandPanel.FocusedList + 1, X);
    return true;
}

function int PortCommandHit(float X, float Y)
{
    local int Index, Row;
    for (Index = 0; Index < PortCommandColumns.Length; ++Index)
        if (PortCommandColumns[Index].RowHeight > 0 && X >= PortCommandColumns[Index].Left
            && X < PortCommandColumns[Index].Left + PortCommandColumns[Index].Width
            && Y >= PortCommandColumns[Index].Top)
        {
            Row = int((Y - PortCommandColumns[Index].Top) / PortCommandColumns[Index].RowHeight);
            if (Row >= 0 && Row < PortCommandColumns[Index].Count)
                return PortCommandColumns[Index].Column * 16 + Row + 1;
        }
    return 0;
}

function bool PortCommandChoose(UTDrawCommandPanel Panel, int Column, int Row)
{
    local int Actual;
    if (Panel == None || Column < 0 || Column > 2 || Row < 0 || Row >= 10)
        return false;
    Actual = Panel.MyLists[Column].Top + Row;
    if (Actual < 0 || Actual >= Panel.MyLists[Column].Values.Length || Panel.MyLists[Column].Values[Actual].bDisabled)
        return false;
    Panel.FocusedList = Column;
    Panel.MyLists[Column].Selection = Row;
    if (Column == 0)
        Panel.FillEmoteList(Panel.MyLists[0].Values[Actual].EmoteTag);
    if (Column == 2 || Panel.EndOfChain())
    {
        if (Panel.PerformCommand() && Panel.UTHudScene != None)
            Panel.UTHudScene.CloseScene(Panel.UTHudScene);
    }
    else if (Column < 1 || Panel.NeedsPRIList())
    {
        Panel.LastFocusedList = Column;
        Panel.FocusedList = Min(Column + 1, 2);
        Panel.TransitionTimer = Panel.TransitionTime;
    }
    return true;
}

/** Looking through a scope (UTWeapon zoom) or steering a Redeemer missile. */
static function bool PortScoped(Pawn P)
{
    local UTWeapon W;
    if (P == None || P.Health <= 0)
        return false;
    if (UTRemoteRedeemer(P) != None)
        return true;
    W = UTWeapon(P.Weapon);
    return W != None && W.GetZoomedState() != ZST_NotZoomed;
}

function HandlePortScrollRequest()
{
    local UIObject Target;
    local int Steps, Index;
    local UTGameInteraction Interaction;
    local UTUIOptionList Options;
    local UIList List;
    local UIComboBox Combo;
    local UTSimpleList Simple;
    local UIScreenObject Ancestor;
    Target = PortScrollTarget;
    Steps = PortScrollSteps;
    if (Steps != 64 && Steps != 65)
        Steps = Clamp(Steps, -8, 8);
    PortScrollSteps = 0;
    if (Target == None)
    {
        // The host retired the gesture: a tap that did not move may press its row.
        if (PortHovering)
            EndPortDrag(PortDragTarget);
        PortHovering = false;
        PortDragTarget = None;
    }
    if (Target == None || (Steps == 0 && !PortHovering) || PortInputMode != 2
        || UIController == None || UIController.SceneClient == None)
        return;
    Interaction = UTGameInteraction(UIController);
    // The popup can cover a row that the original engine still reports as the hover target.
    if (Steps == 64)
    {
        Combo = PortComboAtCursor();
        if (Combo != None)
            Target = Combo.ComboList;
    }
    else if (PortHovering && PortDragTarget != None)
        Target = PortDragTarget;
    if (Interaction == None || !Interaction.ShouldProcessUIInput()
        || Target.GetScene() != UIController.SceneClient.GetActiveScene()
        || !Target.IsVisible() || !Target.IsEnabled(0))
        return;
    Ancestor = Target;
    for (Index = 0; Ancestor != None && Index < 64; ++Index)
    {
        if (!Ancestor.IsVisible())
            return;
        Ancestor = Ancestor.GetParent();
    }
    if (Ancestor != None)
        return;
    Options = UTUIOptionList(Target);
    List = UIList(Target);
    Simple = UTSimpleList(Target);
    if (Steps == 64)
    {
        PortHovering = true;
        PortHoverX = -1;
        PortHoverY = -1;
        BeginPortDrag(Target, Options, List, Simple);
    }
    if (PortHovering)
        HoverPortRow(Options, List, Simple);
    if (Steps == 0 || Steps == 64)
        return;
    if (Steps == 65)
    {
        Combo = PortComboAtCursor();
        if (Combo != None && !PortDragMoved)
            ChoosePortComboItem(Combo);
        else if (Options != None)
            TapPortOption(Options);
        return;
    }
    // Rows from the host scroll the view; the selection stays where it is.
    if (Options != None && Options.GeneratedObjects.Length > 0)
        ScrollPortOptions(Options, PortOptionTop(Options) + Steps);
    else if (List != None)
        List.SetTopIndex(List.TopIndex + Steps, true);
    else if (Simple != None && Simple.List.Length > 0)
        Simple.SelectItem(Clamp(Simple.Selection + Steps, 0, Simple.List.Length - 1));
}

/** The first row an option list shows: the original RepositionOptions keeps
 *  CurrentIndex in the middle, clamped to the ends (UT3.exe 0x698240). */
static function int PortOptionTop(UTUIOptionList Options)
{
    local int Count, Most;
    Count = Options.GeneratedObjects.Length;
    Most = Options.MaxVisibleItems;
    if (Most <= 0 || Count <= Most)
        return 0;
    return Clamp(Options.CurrentIndex - Most / 2, 0, Count - Most);
}

/** Distance between two visible option rows in the list's own pixels. */
static function float PortOptionPitch(UTUIOptionList Options)
{
    local int Index;
    local float Pitch;
    for (Index = 1; Index < Options.GeneratedObjects.Length; ++Index)
    {
        if (Options.GeneratedObjects[Index].OptionObj == None || Options.GeneratedObjects[Index - 1].OptionObj == None
            || !Options.GeneratedObjects[Index].OptionObj.IsVisible() || !Options.GeneratedObjects[Index - 1].OptionObj.IsVisible())
            continue;
        Pitch = Options.GeneratedObjects[Index].OptionY - Options.GeneratedObjects[Index - 1].OptionY;
        if (Pitch > 1)
            return Pitch;
    }
    return Options.GeneratedObjects.Length > 0 ? FMax(Options.GeneratedObjects[0].OptionHeight, 16) : 32.0;
}

/**
 * Shows the rows from Top on without moving the focus: the original list
 * derives its view from CurrentIndex alone, so only that index moves (the
 * native SetSelectedOptionIndex, which also animates the view), and the lit
 * label and the selection bar stay with the focused option (KeepPortFocusLit).
 */
function ScrollPortOptions(UTUIOptionList Options, int Top)
{
    local int Count, Most, Anchor;
    Count = Options.GeneratedObjects.Length;
    Most = Options.MaxVisibleItems;
    if (Most <= 0 || Count <= Most)
        return;
    Anchor = Clamp(Top, 0, Count - Most) + Most / 2;
    if (Anchor == Options.CurrentIndex)
        return;
    if (PortScrolledOptions != Options)
        PortOptionFocused = Options.CurrentIndex;
    Options.SetSelectedOptionIndex(Anchor);
    PortScrolledOptions = Options;
    KeepPortFocusLit(Options);
}

/**
 * The native SetSelectedOptionIndex lights the label of the view's row
 * (SetEnabled, vtable 0x124) and the selection bar follows that row. While the
 * view is away from the focused option, the bar follows its visible row
 * without asking SetSelectedOptionIndex to recenter the list.
 */
function KeepPortFocusLit(UTUIOptionList Options)
{
    local int Index, Focused;
    local UIObject Control;
    local bool bLit;
    local vector Offset;
    local array<UIObject> Background;
    local float Delta;
    Control = Options.GetFocusedControl(false, 0);
    Focused = PortScrolledOptions == Options ? PortOptionFocused :
        (Control != None ? Options.GetObjectInfoIndexFromObject(Control) : INDEX_NONE);
    if (Focused == INDEX_NONE)
        Focused = Options.CurrentIndex;
    for (Index = 0; Index < Options.GeneratedObjects.Length; ++Index)
    {
        bLit = Index == Focused;
        if (Options.GeneratedObjects[Index].LabelObj != None && Options.GeneratedObjects[Index].LabelObj.IsEnabled(0) != bLit)
            Options.GeneratedObjects[Index].LabelObj.SetEnabled(bLit, 0);
    }
    if (Options.BGPrefabInstance != None && Focused >= 0 && Focused < Options.GeneratedObjects.Length)
    {
        if (PortOffsetOptions != Options)
        {
            RestorePortFocusBar();
            PortOffsetOptions = Options;
            Background = Options.BGPrefabInstance.GetChildren(true);
            for (Index = 0; Index < Background.Length; ++Index)
            {
                PortFocusOffsets.Length = Index + 1;
                PortFocusOffsets[Index].Widget = Background[Index];
                PortFocusOffsets[Index].Offset = Background[Index].RenderOffset;
            }
        }
        Options.bAnimatingBGPrefab = false;
        bLit = Options.GeneratedObjects[Focused].OptionObj.IsVisible();
        Options.BGPrefabInstance.SetVisibility(bLit);
        // Prefab artwork has its own transforms; its empty root's offset does not move it.
        if (bLit && Options.CurrentIndex >= 0 && Options.CurrentIndex < Options.GeneratedObjects.Length)
            Delta = Options.GeneratedObjects[Focused].OptionY
                - Options.GeneratedObjects[Options.CurrentIndex].OptionY;
        for (Index = 0; Index < PortFocusOffsets.Length; ++Index)
        {
            Offset = PortFocusOffsets[Index].Offset;
            Offset.Y += Delta;
            PortFocusOffsets[Index].Widget.RenderOffset = Offset;
            PortFocusOffsets[Index].Widget.UpdateRotationMatrix();
        }
    }
    if (Focused == Options.CurrentIndex)
        PortScrolledOptions = None;
}

function RestorePortFocusBar()
{
    local int Index;
    for (Index = 0; Index < PortFocusOffsets.Length; ++Index)
        if (PortFocusOffsets[Index].Widget != None)
        {
            PortFocusOffsets[Index].Widget.RenderOffset = PortFocusOffsets[Index].Offset;
            PortFocusOffsets[Index].Widget.UpdateRotationMatrix();
        }
    PortFocusOffsets.Length = 0;
    PortOffsetOptions = None;
}

/** A finger comes down on a list: what a drag starts from, and what a tap would press. */
function BeginPortDrag(UIObject Target, UTUIOptionList Options, UIList List, UTSimpleList Simple)
{
    PortDragTarget = Target;
    PortDragMoved = false;
    PortDragSlider = false;
    PortDragRow = -1;
    PortDragY = PortCursor(Target).Y;
    PortDragX = PortCursor(Target).X;
    if (Options != None)
    {
        PortDragTop = PortOptionTop(Options);
        PortDragIndex = Options.CurrentIndex;
        PortDragRow = PortOptionRow(Options);
    }
    else if (List != None)
    {
        PortDragTop = List.TopIndex;
        PortDragIndex = List.Index;
        PortDragRow = List.CalculateIndexFromCursorLocation(true);
    }
    else if (Simple != None)
        PortDragIndex = Simple.Selection;
}

/**
 * The host retired a list gesture. A tap that did not move, on the row that
 * was already selected, presses it as Enter or a double click does; the first
 * tap only selects. A quick second tap is the original's own double click.
 */
function EndPortDrag(UIObject Target)
{
    local UIList List;
    local WorldInfo CurrentWorld;
    local float Now;
    List = UIList(Target);
    if (List == None || PortDragMoved || PortDragRow < 0)
        return;
    CurrentWorld = GetCurrentWorldInfo();
    Now = CurrentWorld != None ? CurrentWorld.RealTimeSeconds : 0.0;
    if (Now >= PortLastTapTime && Now - PortLastTapTime < 0.6)
    {
        PortLastTapTime = Now;
        return;
    }
    PortLastTapTime = Now;
    if (PortDragRow != PortDragIndex || List.Index != PortDragIndex || List.bSingleClickSubmission
        || UIController == None || UIController.SceneClient == None
        || List.GetScene() != UIController.SceneClient.GetActiveScene() || !List.IsVisible() || !List.IsEnabled(0))
        return;
    List.PlayUISound(List.SubmitDataSuccessCue, 0);
    List.OnSubmitSelection(List, 0);
    List.ActivateEventByClass(0, class'UIEvent_SubmitListData', List);
}

/** The cursor in a widget's own pixels, measured like the original lists do. */
static function vector PortCursor(UIScreenObject Widget)
{
    local int X, Y;
    local vector2D Pixel;
    local vector Position;
    class'UIRoot'.static.GetCursorPosition(X, Y);
    Pixel.X = X;
    Pixel.Y = Y;
    Position = Widget.PixelToCanvas(Pixel);
    Position.X -= Widget.GetPosition(UIFACE_Left, EVALPOS_PixelViewport);
    Position.Y -= Widget.GetPosition(UIFACE_Top, EVALPOS_PixelViewport);
    return Position;
}

function UIComboBox PortComboAtCursor()
{
    local UIScene Scene;
    local array<UIObject> Children;
    local UIComboBox Combo;
    local int Index;
    if (UIController == None || UIController.SceneClient == None)
        return None;
    Scene = UIController.SceneClient.GetActiveScene();
    if (Scene == None)
        return None;
    Children = Scene.GetChildren(true);
    for (Index = Children.Length - 1; Index >= 0; --Index)
    {
        Combo = UIComboBox(Children[Index]);
        if (Combo != None && Combo.IsVisible() && Combo.IsEnabled(0)
            && Combo.ComboList != None && Combo.ComboList.IsVisible()
            && PortComboItemAtCursor(Combo.ComboList) != INDEX_NONE)
            return Combo;
    }
    return None;
}

static function int PortComboItemAtCursor(UIList List)
{
    local vector Cursor;
    local float Height;
    local int Row, Item;
    Cursor = PortCursor(List);
    Height = List.GetRowHeight();
    if (Cursor.X < 0 || Cursor.X >= List.GetBounds(UIORIENT_Horizontal, EVALPOS_PixelViewport)
        || Cursor.Y < 0 || Height <= 0)
        return INDEX_NONE;
    // The popup's painted rows extend past its layout rectangle.
    Row = int(Cursor.Y / Height);
    Item = List.TopIndex + Row;
    if (Row >= List.GetMaxNumVisibleRows() || Item >= List.GetItemCount())
        return INDEX_NONE;
    return Item;
}

static function ChoosePortComboItem(UIComboBox Combo)
{
    local int Index;
    Index = PortComboItemAtCursor(Combo.ComboList);
    if (Index != INDEX_NONE)
    {
        Combo.ComboList.SetIndex(Index);
        Combo.ListItemSelected(Combo.ComboList, 0);
    }
}

/**
 * The option row under the cursor, by the original drag test of
 * UTUIOptionList.CheckAndUpdateDragging; -2 above the list, -3 below it,
 * -1 between rows.
 */
static function int PortOptionRow(UTUIOptionList Options)
{
    local vector Cursor;
    local int Index;
    Cursor = PortCursor(Options);
    if (Cursor.Y < 0)
        return -2;
    if (Cursor.Y > Options.GetBounds(UIORIENT_Vertical, EVALPOS_PixelViewport))
        return -3;
    for (Index = 0; Index < Options.GeneratedObjects.Length; ++Index)
    {
        if (Cursor.Y >= Options.GeneratedObjects[Index].OptionY
            && Cursor.Y <= Options.GeneratedObjects[Index].OptionY + Options.GeneratedObjects[Index].OptionHeight)
            return Index;
    }
    return -1;
}

/**
 * A finger dragged over a list scrolls it the way a phone's lists move: the
 * rows follow the finger (dragging up shows the rows below) and the selection
 * and focus stay where they were. A short jitter is still a tap. Menu lists
 * (UTSimpleList) keep their original pointing: the row under the finger is
 * highlighted, as a mouse over them does.
 */
function HoverPortRow(UTUIOptionList Options, UIList List, UTSimpleList Simple)
{
    local vector Cursor;
    local WorldInfo CurrentWorld;
    local int X, Y, Rows, Most;
    local float Pitch, Moved;
    local bool bMoved;
    local UISlider Slider;
    local float Horizontal, Left, Width;
    class'UIRoot'.static.GetCursorPosition(X, Y);
    bMoved = X != PortHoverX || Y != PortHoverY;
    PortHoverX = X;
    PortHoverY = Y;
    if (Options != None && Options.GeneratedObjects.Length > 0)
    {
        Pitch = PortOptionPitch(Options);
        Cursor = PortCursor(Options);
        Moved = PortDragY - Cursor.Y;
        Horizontal = Cursor.X - PortDragX;
        if (PortDragRow >= 0 && PortDragRow < Options.GeneratedObjects.Length)
            Slider = UISlider(Options.GeneratedObjects[PortDragRow].OptionObj);
        if (Slider != None && !PortDragMoved && Abs(Horizontal) > FMax(8, Abs(Moved)))
            PortDragSlider = true;
        if (PortDragSlider && Slider != None)
        {
            // Keep drag updates on their original slider even when focus would recenter its list.
            Left = Slider.GetPosition(UIFACE_Left, EVALPOS_PixelViewport);
            Width = Slider.GetBounds(UIORIENT_Horizontal, EVALPOS_PixelViewport);
            if (Width > 1 && Slider.IsEnabled(0) && Slider.SetValue(FClamp((X - Left) / Width, 0.0, 1.0), true))
                Slider.NotifyValueChanged(0);
            return;
        }
        if (!PortDragMoved && Abs(Moved) < FMax(8, Pitch * 0.35))
            return;
        PortDragMoved = true;
        ScrollPortOptions(Options, PortDragTop + Round(Moved / Pitch));
    }
    else if (List != None && List.GetItemCount() > 0)
    {
        Pitch = FMax(List.GetRowHeight(), 8);
        Moved = PortDragY - PortCursor(List).Y;
        if (!PortDragMoved && Abs(Moved) < FMax(8, Pitch * 0.35))
            return;
        PortDragMoved = true;
        Most = Max(0, List.GetItemCount() - List.GetMaxNumVisibleRows());
        Rows = Clamp(PortDragTop + Round(Moved / Pitch), 0, Most);
        if (Rows != List.TopIndex)
            List.SetTopIndex(Rows, true);
    }
    else if (Simple != None && Simple.List.Length > 0)
    {
        Cursor = PortCursor(Simple);
        // Held beyond a menu list's edge, the selection steps at most every 0.12 s.
        CurrentWorld = GetCurrentWorldInfo();
        if (Cursor.Y < 0 || Cursor.Y > Simple.GetBounds(UIORIENT_Vertical, EVALPOS_PixelViewport))
        {
            if (CurrentWorld == None || (CurrentWorld.RealTimeSeconds - PortEdgeTime < 0.12
                && CurrentWorld.RealTimeSeconds >= PortEdgeTime))
                return;
            PortEdgeTime = CurrentWorld.RealTimeSeconds;
            if (Cursor.Y < 0)
                Simple.SelectItem(Max(Simple.Selection - 1, 0));
            else
                Simple.SelectItem(Min(Simple.Selection + 1, Simple.List.Length - 1));
        }
        else if (bMoved && Simple.MouseInBounds())
            Simple.SelectUnderCursor();
    }
}

/**
 * A tap on an option row changes it: a checkbox toggles, an option button
 * takes its next value and wraps to the first, like its own right arrow, and
 * a combo box selects its next list item the same way. Other rows, such as
 * sliders, are only selected.
 */
function TapPortOption(UTUIOptionList Options)
{
    local int Index;
    local UIObject Option;
    local UICheckbox Check;
    local UTUIOptionButton Button;
    local UIComboBox Combo;
    local int Item;
    if (TapPortChrome())
        return;
    Index = PortOptionRow(Options);
    if (Index < 0)
        return;
    Option = Options.GeneratedObjects[Index].OptionObj;
    if (Option == None || !Option.IsEnabled(0))
        return;
    if (Index != Options.CurrentIndex)
        Options.SelectItem(Index, 0);
    Check = UICheckbox(Option);
    Button = UTUIOptionButton(Option);
    Combo = UIComboBox(Option);
    if (Check != None && !Check.IsChecked() && PortOpenALBlocked(Options, Index))
        ++PortOpenALRequest;
    else if (Check != None)
        Check.SetValue(!Check.IsChecked(), 0);
    else if (Combo != None)
    {
        // Through its own hidden list: SelectedItemChanged updates the text and notifies.
        if (Combo.ComboList != None && Combo.ComboList.IsHidden() && Combo.ComboList.GetItemCount() > 1)
        {
            Item = Combo.ComboList.Index + 1;
            if (Item >= Combo.ComboList.GetItemCount())
                Item = 0;
            Combo.ComboList.SetIndex(Item);
        }
    }
    else if (Button != None)
    {
        if (Button.HasNextValue())
            Button.OnMoveSelectionRight(0);
        else if (Button.GetCurrentIndex() != 0)
        {
            Button.SetCurrentIndex(0);
            Button.PlayUISound(Button.IncrementCue, 0);
        }
    }
}

/** The tab control of the active scene: the front end's panels or the in-game menu. */
function UITabControl PortActiveTabs()
{
    local UIScene Scene;
    if (UIController == None || UIController.SceneClient == None)
        return None;
    Scene = UIController.SceneClient.GetActiveScene();
    if (UTUIFrontEnd(Scene) != None)
        return UTUIFrontEnd(Scene).TabControl;
    if (UTUIScene_MidGameMenu(Scene) != None)
        return UTUIScene_MidGameMenu(Scene).TabControl;
    return None;
}

/**
 * The tab a press beside the original tab row belongs to: the row is a thin
 * line of captions, so it reaches its own height (at least 8% of the screen)
 * above and below, and every gap goes to the nearest button. -1 elsewhere.
 */
function int PortNearTab(UITabControl Tabs)
{
    local int Index, Count, X, Y, Best;
    local UITabPage Page;
    local UITabButton Button;
    local float Left, Top, Right, Bottom, RowTop, RowBottom, RowLeft, RowRight, Distance, BestDistance, Reach;
    local vector2D Size;
    if (Tabs == None || !Tabs.IsVisible())
        return -1;
    class'UIRoot'.static.GetCursorPosition(X, Y);
    Count = Tabs.GetPageCount();
    RowTop = 1000000;
    RowBottom = -1000000;
    RowLeft = 1000000;
    RowRight = -1000000;
    Best = -1;
    BestDistance = 1000000;
    for (Index = 0; Index < Count; ++Index)
    {
        Page = Tabs.GetPageAtIndex(Index);
        Button = Page != None ? Page.GetTabButton() : None;
        if (Button == None || !Button.IsVisible() || !Button.IsEnabled(0))
            continue;
        Left = Button.GetPosition(UIFACE_Left, EVALPOS_PixelViewport);
        Top = Button.GetPosition(UIFACE_Top, EVALPOS_PixelViewport);
        Right = Button.GetPosition(UIFACE_Right, EVALPOS_PixelViewport);
        Bottom = Button.GetPosition(UIFACE_Bottom, EVALPOS_PixelViewport);
        RowTop = FMin(RowTop, Top);
        RowBottom = FMax(RowBottom, Bottom);
        RowLeft = FMin(RowLeft, Left);
        RowRight = FMax(RowRight, Right);
        Distance = X < Left ? Left - X : (X > Right ? X - Right : 0.0);
        if (Distance < BestDistance)
        {
            BestDistance = Distance;
            Best = Index;
        }
    }
    GetViewportSize(Size);
    Reach = FMax(RowBottom - RowTop, Size.Y * 0.08);
    if (Best < 0 || RowBottom <= RowTop || Y < RowTop - Reach || Y > RowBottom + Reach
        || X < RowLeft - Reach || X > RowRight + Reach)
        return -1;
    return Best;
}

function UTUIButtonBarButton PortNearButtonBar()
{
    local UIScene Scene;
    local array<UIObject> Children;
    local UTUIButtonBar Bar;
    local UTUIButtonBarButton Button, Best;
    local int Index, Item, X, Y;
    local float Left, Right, Top, Bottom, RowTop, RowBottom, RowLeft, RowRight, Reach;
    local float Distance, BestDistance, CenterDistance, BestCenter;
    local vector2D Size;
    if (UIController == None || UIController.SceneClient == None)
        return None;
    Scene = UIController.SceneClient.GetActiveScene();
    if (Scene == None)
        return None;
    class'UIRoot'.static.GetCursorPosition(X, Y);
    Children = Scene.GetChildren(true);
    for (Item = 0; Item < Children.Length; ++Item)
    {
        Bar = UTUIButtonBar(Children[Item]);
        if (Bar == None || !Bar.IsVisible())
            continue;
        Best = None;
        BestDistance = 1000000;
        RowTop = 1000000;
        RowBottom = -1000000;
        RowLeft = 1000000;
        RowRight = -1000000;
        for (Index = 0; Index < 6; ++Index)
        {
            Button = Bar.Buttons[Index];
            if (Button == None || !Button.IsVisible() || !Button.IsEnabled(0) || Button.OnClicked == None)
                continue;
            Left = Button.GetPosition(UIFACE_Left, EVALPOS_PixelViewport);
            Right = Button.GetPosition(UIFACE_Right, EVALPOS_PixelViewport);
            Top = Button.GetPosition(UIFACE_Top, EVALPOS_PixelViewport);
            Bottom = Button.GetPosition(UIFACE_Bottom, EVALPOS_PixelViewport);
            RowTop = FMin(RowTop, Top);
            RowBottom = FMax(RowBottom, Bottom);
            RowLeft = FMin(RowLeft, Left);
            RowRight = FMax(RowRight, Right);
            Distance = Square(X - FClamp(X, Left, Right)) + Square(Y - FClamp(Y, Top, Bottom));
            CenterDistance = Square(X - (Left + Right) * 0.5) + Square(Y - (Top + Bottom) * 0.5);
            if (Distance < BestDistance || (Distance == BestDistance && CenterDistance < BestCenter))
            {
                Best = Button;
                BestDistance = Distance;
                BestCenter = CenterDistance;
            }
        }
        GetViewportSize(Size);
        Reach = FMax(RowBottom - RowTop, Size.Y * 0.08);
        if (Best != None && RowBottom > RowTop && Y >= RowTop - Reach && Y <= RowBottom + Reach
            && X >= RowLeft - Reach && X <= RowRight + Reach)
            return Best;
    }
    return None;
}

function bool TapPortChrome()
{
    local UTUIButtonBarButton Button;
    local UITabControl Tabs;
    local UITabPage Page;
    local int Index;
    Button = PortNearButtonBar();
    if (Button != None)
    {
        Button.PlayUISound(Button.ClickedCue, 0);
        Button.OnClicked(Button, 0);
        return true;
    }
    Tabs = PortActiveTabs();
    Index = PortNearTab(Tabs);
    if (Index < 0)
        return false;
    Page = Tabs.GetPageAtIndex(Index);
    if (Page != None && Page != Tabs.ActivePage && Tabs.ActivatePage(Page, 0, true))
        Page.GetTabButton().PlayUISound(Page.GetTabButton().ClickedCue, 0);
    return true;
}

/** HandleInputKey, before the UI: a press beside the tab row switches the nearest tab. */
function bool PortTabKey(int ControllerId, name Key, EInputEvent EventType, float AmountDepressed, optional bool bGamepad)
{
    local UITabControl Tabs;
    local UITabPage Page;
    local UITabButton Button;
    local UTUIButtonBarButton BarButton;
    local UIComboBox Combo;
    local int Index;
    local int X, Y, Hit;
    if (Key != 'LeftMouseButton' || PortInputMode != 2)
        return false;
    if (PortCommandPanel != None && UIController != None && UIController.SceneClient != None
        && UIController.SceneClient.GetActiveScene() == PortCommandPanel.GetScene())
    {
        class'UIRoot'.static.GetCursorPosition(X, Y);
        Hit = PortCommandHit(X, Y);
        if (EventType == IE_Pressed || EventType == IE_DoubleClick)
        {
            PortCommandPress = Hit;
            return Hit > 0;
        }
        if (EventType == IE_Released)
        {
            Index = PortCommandPress;
            PortCommandPress = 0;
            if (Index > 0 && Index == Hit)
                PortCommandChoose(PortCommandPanel, (Index - 1) / 16, (Index - 1) % 16);
            return Index > 0;
        }
    }
    Tabs = PortActiveTabs();
    if (EventType == IE_Released)
    {
        Combo = PortComboPress;
        PortComboPress = None;
        if (Combo != None)
        {
            if (Combo == PortComboAtCursor() && !PortDragMoved)
                ChoosePortComboItem(Combo);
            return true;
        }
        BarButton = PortButtonPress;
        PortButtonPress = None;
        if (BarButton != None)
        {
            if (PortNearButtonBar() == BarButton)
            {
                BarButton.PlayUISound(BarButton.ClickedCue, 0);
                BarButton.OnClicked(BarButton, 0);
            }
            return true;
        }
        // The UI never saw this press, so it gets no release either.
        Index = PortTabPress;
        PortTabPress = -1;
        if (Index < 0 || Tabs == None || Index >= Tabs.GetPageCount() || PortNearTab(Tabs) != Index)
            return Index >= 0;
        Page = Tabs.GetPageAtIndex(Index);
        Button = Page != None ? Page.GetTabButton() : None;
        if (Page != None && Page != Tabs.ActivePage && Tabs.ActivatePage(Page, 0, true) && Button != None)
            Button.PlayUISound(Button.ClickedCue, 0);
        return true;
    }
    if (EventType != IE_Pressed && EventType != IE_DoubleClick)
        return false;
    PortComboPress = PortComboAtCursor();
    if (PortComboPress != None)
        return true;
    PortButtonPress = PortNearButtonBar();
    if (PortButtonPress != None)
        return true;
    PortTabPress = PortNearTab(Tabs);
    return PortTabPress >= 0;
}


function bool ActivateRequestedPortPage(UTUIFrontEnd_SettingsPanels Panels)
{
    local UTGameInteraction Interaction;
    if (!PortMenuPending || !PortPageReady || Panels != PortPanels || PortPage == None || Panels.TabControl == None
        || Panels.OnNotifyOptionChanged == None || Panels.OnMarkProfileDirty == None)
        return false;
    if (UIController == None || UIController.SceneClient == None
        || UIController.SceneClient.GetActiveScene() != Panels)
        return false;
    Interaction = UTGameInteraction(UIController);
    if (Interaction != None && !Interaction.ShouldProcessUIInput())
        return false;
    if (Panels.TabControl.ActivePage != PortPage && !Panels.TabControl.ActivatePage(PortPage, 0, true))
        return false;
    PortMenuPending = false;
    PortRequestedPanelPath = "";
    return true;
}

function HandlePortMenuRequest(float DeltaTime)
{
    local int Index;
    local UTUIFrontEnd_SettingsPanels Panels;
    local UTUIFrontEnd_Settings Settings;
    local UTUIScene SceneOwner;
    local UIScene OpenedScene;
    local UTUIScene_MidGameMenu MidGameMenu;
    local UTUITabPage_MidGameSettings MidGameSettings;
    if (PortMenuRequest == 2 || PortMenuRequest == 3)
    {
        if (PortStore == None || PortStore.Settings == None)
            return;
        PortStore.Settings.touchVisible = PortMenuRequest == 3;
        PortStore.Settings.SaveConfig();
        PortMenuRequest = 0;
        return;
    }
    if (PortMenuRequest != 0)
    {
        PortMenuRequest = 0;
        PortMenuPending = true;
        PortRequestedPanelPath = "";
        NextMenuCheck = 0;
        NextPanelCheck = 0;
    }
    if (!PortMenuPending || UIController == None || UIController.SceneClient == None)
        return;
    // Gameplay callers open the original pause menu first. Never open unpaused
    // settings solely because a host request arrived during gameplay/loading.
    if (!UIController.SceneClient.IsUIActive(2))
        return;
    for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
    {
        Panels = UTUIFrontEnd_SettingsPanels(UIController.SceneClient.ActiveScenes[Index]);
        if (Panels != None)
        {
            PortRequestedPanelPath = PathName(Panels);
            NextPanelCheck = 0;
            ActivateRequestedPortPage(Panels);
            return;
        }
    }
    // The original parent binds publisher/profile-save delegates when opening
    // its panels. Wait for that activation instead of opening panels directly.
    for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
    {
        Settings = UTUIFrontEnd_Settings(UIController.SceneClient.ActiveScenes[Index]);
        if (Settings != None)
        {
            PortRequestedPanelPath = PathName(Settings);
            return;
        }
    }
    // Back may close a newly opened scene before its page becomes activatable.
    // Respect that cancellation instead of reopening it on the following Tick.
    if (PortRequestedPanelPath != "")
    {
        PortMenuPending = false;
        PortRequestedPanelPath = "";
        return;
    }
    NextMenuCheck -= DeltaTime;
    if (NextMenuCheck > 0)
        return;
    NextMenuCheck = 0.25;
    if (!class'UIInteraction'.static.IsMenuLevel())
    {
        for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
        {
            MidGameMenu = UTUIScene_MidGameMenu(UIController.SceneClient.ActiveScenes[Index]);
            if (MidGameMenu != None)
                break;
        }
        if (MidGameMenu == None || MidGameMenu.TabControl == None)
            return;
        MidGameSettings = UTUITabPage_MidGameSettings(MidGameMenu.FindChild('SettingsTab', true));
        if (MidGameSettings != None)
        {
            // Its original ActivatePage opens AdvancedOptions, switches the
            // frontend skin, and installs the matching AdvancedClosed restore.
            MidGameMenu.TabControl.ActivatePage(MidGameSettings, 0, true);
            // Remember the real original opening now: Back may close it before
            // the next viewport Tick has a chance to observe the parent.
            for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
            {
                OpenedScene = UIController.SceneClient.ActiveScenes[Index];
                if (UTUIFrontEnd_Settings(OpenedScene) != None
                    || UTUIFrontEnd_SettingsPanels(OpenedScene) != None)
                {
                    PortRequestedPanelPath = PathName(OpenedScene);
                    break;
                }
            }
        }
        return;
    }
    SceneOwner = UTUIScene(UIController.SceneClient.GetActiveScene());
    if (SceneOwner == None)
        return;
    OpenedScene = SceneOwner.OpenSceneByName(class'UTUIFrontEnd_MainMenu'.default.SettingsScene);
    if (OpenedScene != None)
        PortRequestedPanelPath = PathName(OpenedScene);
}

event bool Init(out string OutError)
{
    if (!Super.Init(OutError))
        return false;
    // The stock menu reads this during its opening animation, before viewport Tick.
    if (!class'UTUIFrontEnd_LoginScreen'.default.bAutoLogin)
        class'UIRoot'.static.SetDataStoreStringValue("<Registry:ShownLoginScreen>", "1");
    return true;
}

function HandlePortStartupLogin()
{
    local UTUIFrontEnd_MainMenu Menu;
    local OnlinePlayerInterface Player;
    local OnlineAccountInterface Account;
    local byte ControllerId;
    local string LocalName, SavedName;
    if (PortStartupLoginHandled || UIController == None || UIController.SceneClient == None ||
        GamePlayers.Length == 0 || !class'UIInteraction'.static.IsMenuLevel())
        return;
    if (class'UTUIFrontEnd_LoginScreen'.default.bAutoLogin)
    {
        PortStartupLoginHandled = true;
        return;
    }
    Account = class'UTUIScene'.static.GetAccountInterface();
    Player = class'UTUIScene'.static.GetPlayerInterface();
    if (Account == None || Player == None || !Account.IsKeyValid())
        return;
    PortStartupLoginHandled = true;
    // Keep the stock offline profile without opening the sign-in scene or its modal dialog.
    ControllerId = GamePlayers[0].ControllerId;
    if (class'UTUIFrontEnd_LoginScreen'.default.PlayerNames.Length > 0)
        LocalName = class'UTUIFrontEnd_LoginScreen'.default.PlayerNames[0];
    SavedName = class'AndroidPortOnline'.default.OfflineProfileName;
    if (LocalName == "")
        LocalName = SavedName;
    if (Player.GetLoginStatus(ControllerId) == LS_NotLoggedIn && Player.Login(ControllerId, LocalName, "", true))
    {
        Menu = UTUIFrontEnd_MainMenu(UIController.SceneClient.GetActiveScene());
        if (Menu != None && Menu.IsInitialized())
            Menu.SetupButtonBar();
        // "Play offline" with an empty name must return to this profile too. Login took the name only if its file exists.
        if (SavedName != "" && Player.GetPlayerNickname(ControllerId) ~= SavedName)
        {
            PortProfileSubsystem = class'GameEngine'.static.GetOnlineSubsystem();
            PortProfileName = SavedName;
            PortProfileCommand = 1;
        }
    }
}

function bool PreparePortStores()
{
    local DataStoreClient Stores;
    Stores = UIController.DataStoreManager;
    if (Stores == None)
        return false;
    if (PortStore == None)
    {
        PortStore = AndroidPortDataStore(Stores.FindDataStore('AndroidPort'));
        if (PortStore == None)
        {
            PortStore = Stores.CreateDataStore(class'AndroidPortDataStore');
            if (PortStore == None || !Stores.RegisterDataStore(PortStore))
                return false;
        }
    }
    PortStore.EnsureSettings();
    if (PortValueStore == None)
    {
        PortValueStore = AndroidPortValueStore(Stores.FindDataStore('AndroidPortValues'));
        if (PortValueStore == None)
        {
            PortValueStore = Stores.CreateDataStore(class'AndroidPortValueStore');
            if (PortValueStore == None || !Stores.RegisterDataStore(PortValueStore))
                return false;
        }
    }
    // StringList's native accessors cannot dispatch scalar script fields.
    PortValueStore.Settings = PortStore.Settings;
    return true;
}

static function string FormatPortCDKey(int Seed)
{
    local array<byte> Data;
    local int Second, Checksum, Index, Remainder, Start, Count, GroupIndex;
    local byte Group[5], Encoded[8];
    local string Key;
    Data.Length = 10;
    Checksum = 0;
    Key = "";
    Data[0] = byte(((Seed >>> 16) & 255) ^ 1);
    Data[1] = byte(Seed >>> 24);
    Data[2] = byte(Seed);
    Data[3] = byte(Seed >>> 8);
    Second = 2 * (Seed ^ 0x31443772);
    Data[4] = byte(Second);
    Data[5] = byte(Second >>> 8);
    Data[6] = byte(Second >>> 16);
    Data[7] = byte(Second >>> 24);
    for (Index = 0; Index < 8; ++Index)
        Checksum = Data[Index] - 1664117991 * Checksum;
    Remainder = 0;
    for (Index = 31; Index >= 0; --Index)
    {
        Remainder = (Remainder << 1) | ((Checksum >>> Index) & 1);
        if (Remainder >= 65521)
            Remainder -= 65521;
    }
    Checksum = 1727 ^ Remainder;
    Data[8] = byte(Checksum);
    Data[9] = byte(Checksum >>> 8);
    for (Start = 0; Start < Data.Length; Start += 5)
    {
        for (GroupIndex = 0; GroupIndex < 5; ++GroupIndex)
            Group[GroupIndex] = Data[Start + GroupIndex];
        for (Count = 0; Count < 8; ++Count)
        {
            Encoded[Count] = byte(Group[0] & 31);
            for (GroupIndex = 0; GroupIndex < 4; ++GroupIndex)
                Group[GroupIndex] = byte((Group[GroupIndex] >> 5) | (Group[GroupIndex + 1] << 3));
            Group[4] = Group[4] >> 5;
        }
        for (Count = 0; Count < 8; ++Count)
            Key $= Mid("ABCDEFGHJKLMNPQRSTUVWXYZ23456789", Encoded[Count], 1);
    }
    return Left(Key, 4) $ "-" $ Mid(Key, 4, 4) $ "-" $ Mid(Key, 8, 4) $ "-" $ Mid(Key, 12, 4);
}

static function string GeneratePortCDKey()
{
    return FormatPortCDKey(Rand(65536) | (Rand(65536) << 16));
}

function bool AcceptStartupCDKey(UTUIFrontEnd_CDKey Scene)
{
    local int Index;
    local string Key;
    if (PortStartupCDKeyHandled || Scene == None || Scene.AccountInterface == None)
        return false;
    for (Index = 0; Index < 4; Index++)
        if (Scene.CDKeyEditBox[Index] == None)
            return false;
    Key = GeneratePortCDKey();
    Scene.CDKeyEditBox[0].SetValue(Left(Key, 4), 0, true);
    Scene.CDKeyEditBox[1].SetValue(Mid(Key, 5, 4), 0, true);
    Scene.CDKeyEditBox[2].SetValue(Mid(Key, 10, 4), 0, true);
    Scene.CDKeyEditBox[3].SetValue(Mid(Key, 15, 4), 0, true);
    PortStartupCDKeyHandled = true;
    Scene.OnAccept();
    return true;
}

event GameSessionEnded()
{
    if (PortMenuScale != None)
        PortMenuScale.Reset();
    PortPanels = None;
    PortPage = None;
    PortAdvancedScene = None;
    PortPageReady = false;
    PortMenuPending = false;
    PortMenuRequest = 0;
    PortRequestedPanelPath = "";
    PortScrollSteps = 0;
    PortScrollTarget = None;
    PortHovering = false;
    PortDragTarget = None;
    PortScrolledOptions = None;
    PortTabPress = -1;
    PortStartupCDKeyHandled = false;
    NextPanelCheck = 0;
    Super.GameSessionEnded();
}

/**
 * A read-only edit box keeps the end of its text in view. The page's combos
 * took their texts before the page had a size, which left nothing in view;
 * setting each text again once the page is placed shows it from the start.
 */
function RefreshPortCombos()
{
    local int Index;
    local UIComboBox Combo;
    local string Value;
    for (Index = 0; Index < PortPage.OptionList.GeneratedObjects.Length; ++Index)
    {
        Combo = UIComboBox(PortPage.OptionList.GeneratedObjects[Index].OptionObj);
        if (Combo == None || Combo.ComboEditbox == None)
            continue;
        Value = Combo.ComboEditbox.GetValue();
        Combo.ComboEditbox.SetValue("", , true);
        Combo.ComboEditbox.SetValue(Value, , true);
    }
}

/** A finger can focus any visible option without moving the list's scroll anchor. */
function PortOptionState(UIScreenObject Sender, int PlayerIndex, UIState NewlyActiveState, optional UIState PreviouslyActiveState)
{
    local UIObject Widget;
    local UTUIOptionList Options;
    local array<UIObject> Children;
    local int Index;
    Widget = UIObject(Sender);
    if (Widget == None || NewlyActiveState == None)
        return;
    // Generated options can be siblings of the list in the scene's widget tree.
    Options = UTUIOptionList(PortScrollTarget);
    if (Options == None || Options.GetObjectInfoIndexFromObject(Widget) == INDEX_NONE)
        Options = UTUIOptionList(PortDragTarget);
    if ((Options == None || Options.GetObjectInfoIndexFromObject(Widget) == INDEX_NONE) && Widget != None && Widget.GetScene() != None)
    {
        Children = Widget.GetScene().GetChildren(true);
        for (Index = 0; Index < Children.Length; ++Index)
        {
            Options = UTUIOptionList(Children[Index]);
            if (Options != None && Options.GetObjectInfoIndexFromObject(Widget) != INDEX_NONE)
                break;
            Options = None;
        }
    }
    if (Options == None)
        return;
    Index = Options.GetObjectInfoIndexFromObject(UIObject(Sender));
    if (Index == INDEX_NONE)
        return;
    if (NewlyActiveState.IsA('UIState_Focused') && (PortScrollTarget == Options || PortDragTarget == Options))
    {
        Options.OnOptionFocused(Sender, Options.GeneratedObjects[Index].OptionProvider);
        PortOptionFocused = Index;
        PortScrolledOptions = Options;
        KeepPortFocusLit(Options);
    }
    else
    {
        if (NewlyActiveState.IsA('UIState_Focused') && PortScrolledOptions == Options)
            PortScrolledOptions = None;
        Options.OnOption_NotifyActiveStateChanged(Sender, PlayerIndex, NewlyActiveState, PreviouslyActiveState);
    }
}

/** The original Hardware OpenAL row, while this Android version cannot run OpenAL (AAudio / EAX). */
function bool PortOpenALBlocked(UTUIOptionList Options, int Index)
{
    return PortStore != None && !PortStore.OpenALAvailable && Options != None && Index >= 0
        && Index < Options.GeneratedObjects.Length
        && Options.GeneratedObjects[Index].OptionProviderName == 'HardwareOpenAL';
}

function PreparePortWidgets()
{
    local array<UIObject> Children;
    local UTUIOptionList Options;
    local UICheckbox Check;
    local UIComboBox Combo;
    local UTUIDataProvider_MenuOption Provider;
    local UILabel Label;
    local UTUITabPage_Options Page;
    local UIObject Parent;
    local string FeatureDescription;
    local int SceneIndex, WidgetIndex, Index;
    local string Value;
    for (SceneIndex = 0; SceneIndex < UIController.SceneClient.ActiveScenes.Length; ++SceneIndex)
    {
        Children = UIController.SceneClient.ActiveScenes[SceneIndex].GetChildren(true);
        for (WidgetIndex = 0; WidgetIndex < Children.Length; ++WidgetIndex)
        {
            Options = UTUIOptionList(Children[WidgetIndex]);
            if (Options != None)
                for (Index = 0; Index < Options.GeneratedObjects.Length; ++Index)
                {
                    if (Options.GeneratedObjects[Index].OptionObj != None)
                        Options.GeneratedObjects[Index].OptionObj.NotifyActiveStateChanged = PortOptionState;
                    Provider = UTUIDataProvider_MenuOption(Options.GeneratedObjects[Index].OptionProvider);
                    if (Provider == None)
                        continue;
                    // Localized engine strings load after config, so replace the live provider and label.
                    if (Options.GeneratedObjects[Index].OptionProviderName == 'EnableHardwarePhysics')
                    {
                        Provider.CustomFriendlyName = PortStore.PhysXCaption;
                        FeatureDescription = PortStore.PhysXDescription;
                    }
                    else if (Options.GeneratedObjects[Index].OptionProviderName == 'HardwareOpenAL')
                    {
                        Provider.CustomFriendlyName = PortStore.OpenALCaption;
                        FeatureDescription = PortStore.OpenALDescription;
                        // A gamepad or key toggles the box itself: it goes back off and the host is asked
                        // for the message, as for a tap.
                        Check = UICheckbox(Options.GeneratedObjects[Index].OptionObj);
                        if (Check != None && Check.IsChecked() && PortOpenALBlocked(Options, Index))
                        {
                            Check.SetValue(false, 0);
                            ++PortOpenALRequest;
                        }
                    }
                    else
                        continue;
                    Label = UILabel(Options.GeneratedObjects[Index].LabelObj);
                    if (Label != None && Label.GetDataStoreBinding() != Provider.CustomFriendlyName)
                        Label.SetDataStoreBinding(Provider.CustomFriendlyName);
                    // A finger focuses a row without moving the list's anchor (PortOptionState).
                    if (Options.CurrentIndex == Index || (PortScrolledOptions == Options && PortOptionFocused == Index))
                    {
                        Parent = Options.GetOwner();
                        while (Parent != None && UTUITabPage_Options(Parent) == None)
                            Parent = Parent.GetOwner();
                        Page = UTUITabPage_Options(Parent);
                        if (Page != None && Page.DescriptionLabel != None)
                            Page.DescriptionLabel.SetDataStoreBinding(FeatureDescription);
                    }
                }
            Combo = UIComboBox(Children[WidgetIndex]);
            if (Combo == None || Combo.ComboEditbox == None || !Combo.IsVisible()
                || Combo.GetBounds(UIORIENT_Horizontal, EVALPOS_PixelViewport) < 1)
                continue;
            // Read-only combo captions are reformatted after scrolling and tab layout, too.
            Value = Combo.ComboEditbox.GetValue();
            Combo.ComboEditbox.SetValue("", , true);
            Combo.ComboEditbox.SetValue(Value, , true);
        }
    }
}

/**
 * A finger is the pointer on Android. The original UI tracks the pointer and
 * its clicks only while it shows a mouse cursor (bDisplayCursor and a cursor
 * without an image stop both), so the cursor in use is drawn transparent.
 */
function HidePortCursor()
{
    local UITexture Cursor;
    if (UIController == None || UIController.SceneClient == None)
        return;
    Cursor = UIController.SceneClient.CurrentMouseCursor;
    if (Cursor == None || (Cursor == PortHiddenCursor && UIController.SceneClient.ActiveSkin == PortCursorSkin))
        return;
    if (PortCursorStyle == None)
    {
        PortCursorStyle = new(Self) class'UIStyle_Image';
        PortCursorStyle.StyleColor = MakeLinearColor(1.0, 1.0, 1.0, 0.0);
        PortCursorStyle.bEnabled = true;
    }
    Cursor.SetImageStyle(PortCursorStyle);
    PortHiddenCursor = Cursor;
    PortCursorSkin = UIController.SceneClient.ActiveSkin;
}

function ClearPortText()
{
    PortTextCommand = 0;
    PortTextValue = "";
    PortTextTarget = None;
    PortTextInput = "";
    PortTextFlags = 0;
    PortTextEpoch = 0;
}

/**
 * PortTextFlags of the native dialog for a receiver holding Length UTF-16 units: bit 0 password,
 * bit 1 the dialog opens empty and its text is typed into the receiver's original InputChar,
 * bit 2 the receiver is the console's line, bit 3 the receiver's text is longer than the dialog
 * can show (with bit 1); bits 8-16 the dialog's limit, 1..256 (one native packet).
 */
static function int PortTextRequest(int Length, int MaxCharacters, bool bPassword, bool bConsole)
{
    local int Flags, Limit;
    Limit = 256;
    if (MaxCharacters > 0)
        Limit = Min(MaxCharacters, Limit);
    if (bPassword)
        Flags = 1;
    // Never shown cut short (a commit would cut the text): the receiver's own InputChar adds to it.
    if (Length > Limit)
        return Flags | 2 | 8 | (256 << 8);
    if (bConsole)
        Flags = Flags | 4;
    return Flags | (Limit << 8);
}

/** The original console takes text while typing or open; chat types into it too (Talk/TeamTalk: StartTyping). */
function bool PortConsoleTyping()
{
    local name ConsoleState;
    if (ViewportConsole == None)
        return false;
    ConsoleState = ViewportConsole.GetStateName();
    return ConsoleState == 'Typing' || ConsoleState == 'Open';
}

/**
 * SetUserText of a field, which keeps the old text when the new one equals it but for the case of
 * ASCII letters (the original compares them with _wcsicmp, UT3.exe 0x0108FAE0): such a change goes
 * through an empty text, so the text the player typed is what the field holds.
 */
static function bool PortSetUserText(UIEditBox Edit, string Value)
{
    if (Edit.StringRenderComponent.SetUserText(Value))
        return true;
    return Edit.GetValue(true) != Value && Edit.StringRenderComponent.SetUserText("")
        && Edit.StringRenderComponent.SetUserText(Value);
}

/** A line as the original Console.AppendInputText types it: 0x20-0xFF without ~ and `. */
static function string PortConsoleText(string Text)
{
    local string Result;
    local int Index, Character;
    for (Index = 0; Index < Len(Text); ++Index)
    {
        Character = Asc(Mid(Text, Index, 1));
        if (Character >= 0x20 && Character < 0x100 && Character != Asc("~") && Character != Asc("`"))
            Result $= Chr(Character);
    }
    return Result;
}

function HandlePortText()
{
    local UIScene Scene;
    local UIEditBox Edit;
    local int Index, Limit;
    local string Value;
    if (PortTextCommand == 0)
        return;
    if (PortInputMode != 2 || PortTextCommand == 3
        || (PortTextCommand != 1 && PortTextEpoch != PortInputEpoch))
    {
        ClearPortText();
        return;
    }
    if (UIController != None && UIController.SceneClient != None)
        Scene = UIController.SceneClient.GetActiveScene();
    if (Scene != None)
        Edit = UIEditBox(Scene.GetFocusedControl(true));
    if (PortTextCommand == 1)
    {
        ClearPortText();
        PortTextEpoch = PortInputEpoch;
        // The console comes before the UI in the viewport's interactions and takes the
        // characters while it is open, so its line is what the player edits.
        if (PortConsoleTyping())
        {
            PortTextFlags = PortTextRequest(Len(ViewportConsole.TypedStr), 0, false, true);
            if ((PortTextFlags & 2) == 0)
                PortTextValue = ViewportConsole.TypedStr;
        }
        else if (Edit != None && !Edit.IsReadOnly())
        {
            Value = Edit.GetValue();
            PortTextFlags = PortTextRequest(Len(Value), Edit.MaxCharacters, Edit.bPasswordMode, false);
            if ((PortTextFlags & 2) == 0)
            {
                PortTextTarget = Edit;
                PortTextValue = Value;
            }
        }
        else
            PortTextFlags = 2 | (256 << 8); // another original text receiver: typed through InputChar
        // Allocate the request buffer with the original FString allocator before native writes.
        for (Index = 0; Index < 256; ++Index)
            PortTextInput $= " ";
        PortTextCommand = -1;
    }
    else if (PortTextCommand == 2)
    {
        Limit = (PortTextFlags >> 8) & 511;
        if ((PortTextFlags & 2) == 0 && Len(PortTextInput) <= Limit && Len(PortTextInput) <= 256)
        {
            if ((PortTextFlags & 4) != 0)
            {
                // The whole line, as the original StartTyping sets it.
                if (PortTextTarget == None && PortConsoleTyping())
                {
                    Value = PortConsoleText(PortTextInput);
                    ViewportConsole.SetInputText(Value);
                    ViewportConsole.SetCursorPos(Len(Value));
                }
            }
            else if (Edit != None && Edit == PortTextTarget && !Edit.IsReadOnly() && Edit.StringRenderComponent != None)
            {
                // As if typed into the field: what its CharacterSet does not take is dropped.
                // User input stays literal, including strings which look like UI markup.
                Value = class'AndroidPortCharacterSet'.static.Filter(PortTextInput, Edit.CharacterSet);
                if (PortSetUserText(Edit, Value))
                    Edit.NotifyValueChanged(0);
            }
        }
        ClearPortText();
    }
}

function PreparePortVideo()
{
    local int Index;
    local UTUIFrontEnd_SettingsVideoAdvanced Advanced;
    for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
    {
        Advanced = UTUIFrontEnd_SettingsVideoAdvanced(UIController.SceneClient.ActiveScenes[Index]);
        if (Advanced != None)
            break;
    }
    if (Advanced != PortAdvancedScene)
    {
        PortAdvancedScene = Advanced;
        if (Advanced != None && Advanced.ButtonBar != None)
            Advanced.ButtonBar.AppendButton(PortStore.MaximumGraphicsCaption, OnPortMaximumGraphics);
    }
}

function bool OnPortMaximumGraphics(UIScreenObject Sender, int PlayerIndex)
{
    local array<EPossibleVideoSettings> Settings;
    local array<int> Values;
    local int Index, Widget, DisplayValue;
    if (PortAdvancedScene == None || PortAdvancedScene.OptionsPage == None)
        return false;
    // Apply the original highest quality buckets, then exclude all blur and bloom.
    Settings.AddItem(PVS_WorldDetail); Values.AddItem(5);
    Settings.AddItem(PVS_TextureDetail); Values.AddItem(5);
    Settings.AddItem(PVS_ScreenPercentage); Values.AddItem(100);
    Settings.AddItem(PVS_EnableMotionBlur); Values.AddItem(0);
    Settings.AddItem(PVS_DepthOfField); Values.AddItem(0);
    Settings.AddItem(PVS_Bloom); Values.AddItem(0);
    Settings.AddItem(PVS_QualityBloom); Values.AddItem(0);
    PortAdvancedScene.SetVideoSettingValueArray(Settings, Values);
    // Direct flags survive ApplyNewSettings only after the preset is marked Custom (0).
    Settings.Length = 0; Values.Length = 0;
    Settings.AddItem(PVS_WorldDetail); Values.AddItem(0);
    Settings.AddItem(PVS_DirectionalLightmaps); Values.AddItem(1);
    Settings.AddItem(PVS_EnableMotionBlur); Values.AddItem(0);
    Settings.AddItem(PVS_DepthOfField); Values.AddItem(0);
    Settings.AddItem(PVS_Bloom); Values.AddItem(0);
    Settings.AddItem(PVS_QualityBloom); Values.AddItem(0);
    PortAdvancedScene.SetVideoSettingValueArray(Settings, Values);
    for (Index = 0; Index < PortAdvancedScene.SettingWidgetMapping.Length; ++Index)
    {
        // The engine saves directional lightmaps now but activates them only after restart.
        DisplayValue = Index == PVS_DirectionalLightmaps ? 1 :
            PortAdvancedScene.GetVideoSettingValue(EPossibleVideoSettings(Index));
        PortAdvancedScene.SetDataStoreStringValue("<Registry:" $ PortAdvancedScene.SettingWidgetMapping[Index] $ ">",
            string(DisplayValue));
        Widget = PortAdvancedScene.OptionsPage.OptionList.GetObjectInfoIndexFromName(PortAdvancedScene.SettingWidgetMapping[Index]);
        if (Widget != INDEX_NONE)
            UIDataStoreSubscriber(PortAdvancedScene.OptionsPage.OptionList.GeneratedObjects[Widget].OptionObj).RefreshSubscriberValue();
    }
    PortAdvancedScene.bCustomizedSettings = true;
    PortAdvancedScene.bRequireRestartWarning = true;
    PortAdvancedScene.UpdateSpecialCaptions();
    LogInternal("AndroidPort maximum graphics applied: original buckets 5, screen 100, motion blur/DOF/bloom disabled");
    return true;
}

event Tick(float DeltaTime)
{
    local int Index;
    local UTUIFrontEnd_SettingsPanels Panels;
    local UIScene TemplateScene;
    local UTUITabPage_Options TemplatePage;
    HandlePortStartupLogin();
    Super.Tick(DeltaTime);
    if (!PortTabsHooked)
    {
        HandleInputKey = PortTabKey;
        PortTabsHooked = true;
    }
    UpdatePortInputContext();
    HandlePortText();
    HidePortCursor();
    HandlePortScrollRequest();
    if (PortScrolledOptions != None)
    {
        if (UIController == None || UIController.SceneClient == None || !PortScrolledOptions.IsVisible()
            || PortScrolledOptions.GetScene() != UIController.SceneClient.GetActiveScene())
            PortScrolledOptions = None;
        else
            KeepPortFocusLit(PortScrolledOptions);
    }
    if (PortOffsetOptions != PortScrolledOptions)
        RestorePortFocusBar();
    HandlePortMenuRequest(DeltaTime);
    NextPanelCheck -= DeltaTime;
    if (NextPanelCheck > 0 || UIController == None || UIController.SceneClient == None)
        return;
    NextPanelCheck = 0.25;
    if (!PreparePortStores())
        return;
    PreparePortVideo();
    PreparePortWidgets();
    for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
        if (AcceptStartupCDKey(UTUIFrontEnd_CDKey(UIController.SceneClient.ActiveScenes[Index])))
            break;
    if (PortMenuScale == None)
        PortMenuScale = new(Self) class'AndroidPortMenuScale';
    if (UIController.SceneClient.IsUIActive(2))
        PortMenuScale.Apply(UIController.SceneClient.ActiveScenes, PortStore.Settings.uiScale);
    else
        PortMenuScale.Prune(UIController.SceneClient.ActiveScenes);
    for (Index = UIController.SceneClient.ActiveScenes.Length - 1; Index >= 0; --Index)
    {
        Panels = UTUIFrontEnd_SettingsPanels(UIController.SceneClient.ActiveScenes[Index]);
        if (Panels == None || Panels.TabControl == None || Panels.HUDTab == None)
            continue;
        if (Panels != PortPanels || PortPage == None)
        {
            PortStore.PrepareSelections();
            // Live option lists contain expanded prefab instances with runtime outers.
            TemplateScene = UIScene(Panels.ObjectArchetype);
            if (TemplateScene == None)
                return;
            TemplatePage = UTUITabPage_Options(TemplateScene.FindChild('pnlHUDSettings', true));
            if (TemplatePage == None || TemplatePage == Panels.HUDTab || TemplatePage.IsInitialized())
                return;
            PortPage = UTUITabPage_Options(Panels.TabControl.CreateTabPage(class'AndroidPortOptionsPage', TemplatePage));
            if (PortPage == None)
                return;
            PortPageReady = false;
            // Runtime widgets initialize only after insertion; PostInitialize sets OptionList.
            if (!Panels.TabControl.InsertPage(PortPage, 0, INDEX_NONE, false))
            {
                PortPage = None;
                return;
            }
            PortPanels = Panels;
        }
        if (!PortPageReady)
        {
            if (PortPage.OptionList == None)
                return;
            PortPage.bAllowResetToDefaults = false;
            PortPage.OnOptionChanged = OnPortOptionChanged;
            PortPage.OptionList.SetDataStoreBinding("<UTOptions:AndroidPort>");
            PortPage.SetDataStoreBinding("ANDROID");
            PortPageReady = true;
            PortComboWait = 0;
            LogInternal("AndroidPort settings page ready: " $ Panels.TabControl.GetPageCount()
                $ " pages, " $ PortPage.OptionList.GeneratedObjects.Length $ " options");
        }
        // The page's first check after it is shown and placed (its combos were filled before it had a size).
        if (PortComboWait < 2 && Panels.TabControl.ActivePage == PortPage && ++PortComboWait == 2)
            RefreshPortCombos();
        ActivateRequestedPortPage(Panels);
        return;
    }
    PortPanels = None;
    PortPage = None;
    PortPageReady = false;
}

defaultproperties
{
    PortInputEpoch=1
    PortTabPress=-1
}

function OnPortOptionChanged(UIScreenObject InObject, name OptionName, int PlayerIndex)
{
    local UIDataStorePublisher Publisher;
    local array<UIDataStore> BoundStores;
    Publisher = UIDataStorePublisher(InObject);
    if (Publisher == None || PortStore == None)
        return;
    if (Publisher.SaveSubscriberValue(BoundStores))
        PortStore.CommitCollection(name(Mid(string(OptionName), 12)));
}
