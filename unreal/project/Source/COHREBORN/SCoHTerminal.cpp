#include "SCoHTerminal.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CoHCustomMeshLoader.h"
#include "CoHGameRules.h"
#include "CoHHQStyle.h"
#include "CoHHeroCharacter.h"
#include "CoHHeroProgress.h"
#include "CoHHeroStage.h"
#include "CoHPowers.h"
#include "Widgets/Input/SSlider.h"

namespace {
/** "Blaster_Ranged.Fire_Blast" -> "Fire Blast" */
FString PrettySet(const FString &Id) {
  FString S = Id;
  int32 Dot;
  if (S.FindLastChar(TEXT('.'), Dot))
    S = S.Mid(Dot + 1);
  return S.Replace(TEXT("_"), TEXT(" "));
}

const TCHAR *EmitterNames[] = {
    TEXT("RIGHT HAND"), TEXT("LEFT HAND"), TEXT("BOTH HANDS"),
    TEXT("EYES"),       TEXT("CHEST"),     TEXT("MOUTH"),
    TEXT("FEET"),       TEXT("BACK"),      TEXT("OVERHEAD")};

struct FSwatch {
  const TCHAR *Name;
  uint32 Hex;
};
const FSwatch Swatches[] = {
    {TEXT("Default"), 0},           {TEXT("Classic fire"), 0xff7a1a},
    {TEXT("Blue flame"), 0x3fa9ff}, {TEXT("Hellfire green"), 0x53e07a},
    {TEXT("Violet"), 0xb05cff},     {TEXT("White hot"), 0xfff4d6},
    {TEXT("Crimson"), 0xe0233a},    {TEXT("Gold"), 0xffc22e}};
} // namespace

// =================================================================== drag to
// turn
/** The open middle of the terminal: drag to turn the hero, double-click to face
 * front. */
class SCoHDragTurn : public SLeafWidget {
public:
  SLATE_BEGIN_ARGS(SCoHDragTurn) {}
  SLATE_ARGUMENT(UCoHFrontend *, Frontend)
  SLATE_END_ARGS()

  void Construct(const FArguments &A) { F = A._Frontend; }
  virtual FVector2D ComputeDesiredSize(float) const override {
    return FVector2D(1, 1);
  }
  virtual int32 OnPaint(const FPaintArgs &, const FGeometry &,
                        const FSlateRect &, FSlateWindowElementList &,
                        int32 Layer, const FWidgetStyle &,
                        bool) const override {
    return Layer;
  }
  virtual FReply OnMouseButtonDown(const FGeometry &,
                                   const FPointerEvent &E) override {
    if (E.GetEffectingButton() != EKeys::LeftMouseButton)
      return FReply::Unhandled();
    return FReply::Handled().CaptureMouse(SharedThis(this));
  }
  virtual FReply OnMouseButtonUp(const FGeometry &,
                                 const FPointerEvent &) override {
    return HasMouseCapture() ? FReply::Handled().ReleaseMouseCapture()
                             : FReply::Unhandled();
  }
  virtual FReply OnMouseMove(const FGeometry &,
                             const FPointerEvent &E) override {
    if (!HasMouseCapture())
      return FReply::Unhandled();
    // drag right: the hero's front follows the mouse to screen right
    if (ACoHHeroStage *S = F.IsValid() ? F->Stage() : nullptr)
      S->Turn(-E.GetCursorDelta().X * .45f);
    return FReply::Handled();
  }
  virtual FReply OnMouseButtonDoubleClick(const FGeometry &,
                                          const FPointerEvent &) override {
    if (ACoHHeroStage *S = F.IsValid() ? F->Stage() : nullptr)
      S->ResetTurn();
    return FReply::Handled();
  }
  virtual FReply OnMouseWheel(const FGeometry &,
                              const FPointerEvent &E) override {
    if (ACoHHeroStage *S = F.IsValid() ? F->Stage() : nullptr)
      S->ZoomCamera(E.GetWheelDelta());
    return FReply::Handled();
  }
  virtual FCursorReply OnCursorQuery(const FGeometry &,
                                     const FPointerEvent &) const override {
    return FCursorReply::Cursor(EMouseCursor::GrabHand);
  }

private:
  TWeakObjectPtr<UCoHFrontend> F;
};

// =================================================================== construct
void SCoHTerminal::Construct(const FArguments &InArgs) {
  F = InArgs._Frontend;
  OnCall = InArgs._OnCall;
  OnNewHero = InArgs._OnNewHero;

  ChildSlot[SNew(SOverlay) + SOverlay::Slot().VAlign(VAlign_Top)[MakeTopBar()] +
            SOverlay::Slot().Padding(
                40, 108, 40,
                72)[SNew(SHorizontalBox) +
                    SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(
                        400)[MakeRoster()]] +
                    SHorizontalBox::Slot().FillWidth(1)[MakeCenter()] +
                    SHorizontalBox::Slot().AutoWidth()[SNew(SBox).WidthOverride(
                        580)[MakeFile()]]]];
  Rebuild();
}

ACoHHeroCharacter *SCoHTerminal::Hero() const {
  return F.IsValid() ? F->StageHero() : nullptr;
}

FString SCoHTerminal::HeroName() const {
  const ACoHHeroCharacter *H = Hero();
  if (H && H->Progress && H->Progress->bHasRecord)
    return H->Progress->Hero.Name;
  const FCoHHeroCard *C = F.IsValid() ? F->ChosenHeroCard() : nullptr;
  return C ? C->Name : FString(TEXT("Starter hero"));
}

void SCoHTerminal::Tick(const FGeometry &Geometry, const double CurrentTime,
                        const float DeltaTime) {
  SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
  if (!F.IsValid())
    return;
  if (F->HeroesRevision() != BuiltRevision || BuiltHero.Get() != Hero())
    Rebuild();
}

// =================================================================== top bar
TSharedRef<SWidget> SCoHTerminal::MakeTopBar() {
  return SNew(SVerticalBox) +
         SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(
             84)[SNew(SBorder)
                     .BorderImage(
                         HQ::Box(HQ::C(0x081224, .78f), HQ::Clear(), 0.f, 0.f))
                     .Padding(FMargin(36, 0))
                     .VAlign(VAlign_Center)
                         [SNew(SHorizontalBox) +
                          SHorizontalBox::Slot().AutoWidth().VAlign(
                              VAlign_Center)[Emblem()] +
                          SHorizontalBox::Slot()
                              .AutoWidth()
                              .VAlign(VAlign_Center)
                              .Padding(14, 0, 0, 0)
                                  [SNew(SVerticalBox) +
                                   SVerticalBox::Slot().AutoHeight()[HQ::Text(
                                       TEXT("HERO CORPS TERMINAL"),
                                       HQ::Title(28), HQ::Ink())] +
                                   SVerticalBox::Slot().AutoHeight().Padding(
                                       0, 2, 0, 0)[HQ::Text(
                                       TEXT("FREEDOM CORPS NETWORK  |  PARAGON "
                                            "CITY  |  SECURE LINK"),
                                       HQ::Label(11), HQ::Sky())]] +
                          SHorizontalBox::Slot().FillWidth(1) +
                          SHorizontalBox::Slot()
                              .AutoWidth()
                              .VAlign(VAlign_Center)
                              .Padding(0, 0, 24, 0)
                                  [SNew(STextBlock)
                                       .Font(HQ::Label(13))
                                       .ColorAndOpacity_Lambda([this] {
                                         int32 N = 0;
                                         if (F.IsValid())
                                           for (const FCoHServerEntry &E :
                                                F->Servers())
                                             N += E.State == FCoHServerEntry::
                                                                 EState::Online;
                                         return FSlateColor(N > 0 ? HQ::Green()
                                                                  : HQ::Dim());
                                       })
                                       .Text_Lambda([this] {
                                         int32 N = 0;
                                         if (F.IsValid())
                                           for (const FCoHServerEntry &E :
                                                F->Servers())
                                             N += E.State == FCoHServerEntry::
                                                                 EState::Online;
                                         return FText::FromString(
                                             N == 1
                                                 ? FString(
                                                       TEXT("1 ALLIED SERVER "
                                                            "ONLINE"))
                                                 : FString::Printf(
                                                       TEXT("%d ALLIED SERVERS "
                                                            "ONLINE"),
                                                       N));
                                       })] +
                          SHorizontalBox::Slot()
                              .AutoWidth()
                              .VAlign(VAlign_Center)
                              .Padding(0, 0, 10, 0)[HQ::Button(
                                  TEXT("SETTINGS"), HQ::EBtn::Secondary,
                                  FOnClicked::CreateLambda([this] {
                                    if (F.IsValid())
                                      F->OpenGraphics();
                                    return FReply::Handled();
                                  }),
                                  true, 13.f, 40.f)] +
                          SHorizontalBox::Slot().AutoWidth().VAlign(
                              VAlign_Center)[HQ::Button(
                              TEXT("EXIT"), HQ::EBtn::Danger,
                              FOnClicked::CreateLambda([this] {
                                if (F.IsValid()) {
                                  if (bLooksChanged) {
                                    F->SaveStageLooks();
                                    bLooksChanged = false;
                                  }
                                  if (bCostumeChanged) {
                                    F->SaveStageCostume();
                                    bCostumeChanged = false;
                                  }
                                  F->QuitGame();
                                }
                                return FReply::Handled();
                              }),
                              true, 13.f, 40.f)]]]] +
         SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(
             1)[SNew(SImage)
                    .Image(HQ::White())
                    .ColorAndOpacity(FSlateColor(HQ::Sky(.28f)))]];
}

// =================================================================== roster
// (left)
TSharedRef<SWidget> SCoHTerminal::MakeRoster() {
  return GlassPanel(
      SNew(SVerticalBox) +
          SVerticalBox::Slot().AutoHeight().Padding(
              0, 0, 0,
              14)[HQ::Text(TEXT("YOUR HEROES"), HQ::Label(13), HQ::Sky())] +
          SVerticalBox::Slot().FillHeight(
              1)[SNew(SScrollBox) +
                 SScrollBox::Slot()[SAssignNew(RosterRows, SVerticalBox)]] +
          SVerticalBox::Slot().AutoHeight().Padding(
              0, 14, 0,
              0)[HQ::Button(TEXT("+  RECRUIT NEW HERO"), HQ::EBtn::Secondary,
                            FOnClicked::CreateLambda([this] {
                              OnNewHero.ExecuteIfBound();
                              return FReply::Handled();
                            }))] +
          SVerticalBox::Slot().AutoHeight().Padding(
              0, 12, 0,
              0)[SNew(STextBlock)
                     .Font(HQ::Body(13))
                     .ColorAndOpacity(FSlateColor(HQ::Dim()))
                     .AutoWrapText(true)
                     .Text(FText::FromString(
                         TEXT("Heroes live on this PC. Changes made here go to "
                              "the host the next time you join a server.")))],
      FMargin(22, 22));
}

// =================================================================== center:
// the hero on the pedestal
TSharedRef<SWidget> SCoHTerminal::MakeCenter() {
  return SNew(SOverlay) +
         SOverlay::Slot()[SNew(SCoHDragTurn).Frontend(F.Get())] +
         SOverlay::Slot()
             .VAlign(VAlign_Top)
             .HAlign(HAlign_Center)
             .Padding(0, 6, 0,
                      0)[SNew(STextBlock)
                             .Visibility(EVisibility::HitTestInvisible)
                             .Font(HQ::Label(11))
                             .ColorAndOpacity(FSlateColor(HQ::Sky(.7f)))
                             .Text(FText::FromString(
                                 TEXT("DRAG TO TURN  |  SCROLL TO ZOOM  |  "
                                      "DOUBLE-CLICK TO FACE FRONT")))] +
         SOverlay::Slot()
             .VAlign(VAlign_Bottom)
             .HAlign(HAlign_Center)
             .Padding(
                 0, 0, 0,
                 10)[SNew(SVerticalBox) +
                     SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
                         [SNew(STextBlock)
                              .Visibility(EVisibility::HitTestInvisible)
                              .Font(HQ::Title(46))
                              .ColorAndOpacity(FSlateColor(HQ::Ink()))
                              .ShadowOffset(FVector2D(0, 2))
                              .ShadowColorAndOpacity(HQ::Night(.9f))
                              .Text_Lambda([this] {
                                return FText::FromString(HeroName().ToUpper());
                              })] +
                     SVerticalBox::Slot()
                         .AutoHeight()
                         .HAlign(HAlign_Center)
                         .Padding(0, 2, 0, 16)
                             [SNew(STextBlock)
                                  .Visibility(EVisibility::HitTestInvisible)
                                  .Font(HQ::Label(13))
                                  .ColorAndOpacity(FSlateColor(HQ::C(0xffd38a)))
                                  .ShadowOffset(FVector2D(0, 1))
                                  .ShadowColorAndOpacity(HQ::Night(.9f))
                                  .Text_Lambda([this] {
                                    const ACoHHeroCharacter *H = Hero();
                                    if (!H || !H->Progress ||
                                        !H->Progress->bHasRecord)
                                      return FText::FromString(
                                          TEXT("HERO FILE NOT LOADED"));
                                    const FCoHHeroRecord &R = H->Progress->Hero;
                                    FCoHHeroCard C;
                                    C.Class = R.Class;
                                    FString Line = FString::Printf(
                                        TEXT("LEVEL %d  %s"), R.Level,
                                        *C.ArchetypeName().ToUpper());
                                    if (!R.Origin.IsEmpty())
                                      Line +=
                                          TEXT("  |  ") + R.Origin.ToUpper();
                                    return FText::FromString(Line);
                                  })] +
                     SVerticalBox::Slot().AutoHeight().HAlign(
                         HAlign_Center)[SNew(SBox).MinDesiredWidth(
                         360)[HQ::ButtonT(
                         TAttribute<FText>::CreateLambda([this] {
                           return FText::FromString(TEXT("CALL ") +
                                                    HeroName().ToUpper());
                         }),
                         HQ::EBtn::Primary, FOnClicked::CreateLambda([this] {
                           // unsaved looks and costume edits go with the hero
                           if (bLooksChanged && F.IsValid()) {
                             F->SaveStageLooks();
                             bLooksChanged = false;
                           }
                           if (bCostumeChanged && F.IsValid()) {
                             F->SaveStageCostume();
                             bCostumeChanged = false;
                           }
                           OnCall.ExecuteIfBound();
                           return FReply::Handled();
                         }),
                         true, 20.f, 60.f)]] +
                     SVerticalBox::Slot()
                         .AutoHeight()
                         .HAlign(HAlign_Center)
                         .Padding(
                             0, 8, 0,
                             0)[SNew(STextBlock)
                                    .Visibility(EVisibility::HitTestInvisible)
                                    .Font(HQ::Body(13))
                                    .ColorAndOpacity(FSlateColor(HQ::Muted()))
                                    .Text(FText::FromString(
                                        TEXT("Then join a friend's server or "
                                             "host your own")))]];
}

// =================================================================== hero file
// (right)
TSharedRef<SWidget> SCoHTerminal::MakeFile() {
  TSharedRef<SHorizontalBox> Tabs = SNew(SHorizontalBox);
  const TCHAR *Names[] = {TEXT("PROFILE"), TEXT("COSTUME"), TEXT("POWERS"),
                          TEXT("NEMESIS FILE"), TEXT("DATABASE")};
  for (int32 i = 0; i < 5; ++i) {
    const EPage Me = (EPage)i;
    Tabs->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Names[i]))
            .Font(HQ::Label(12))
            .ColorAndOpacity_Lambda([this, Me] {
              return FSlateColor(Page == Me ? FLinearColor::White
                                            : HQ::Muted());
            }),
        TAttribute<bool>::CreateLambda([this, Me] { return Page == Me; }),
        FOnClicked::CreateLambda([this, Me] {
          Page = Me;
          if (Me != EPage::Costume && F.IsValid())
            if (ACoHHeroStage *St = F->Stage())
              St->SetCameraFocus(false);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Blue(), 4.f, 1.f),
        HQ::Box(HQ::Clear(), HQ::Clear(), 4.f, 0.f),
        HQ::Box(HQ::Blue(.14f), HQ::Sky(.3f), 4.f, 1.f), FMargin(12, 10))];
  }

  return GlassPanel(
      SNew(SVerticalBox) +
          SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[Tabs] +
          SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0,
                                                    12)[MakeAnimTestBar()] +
          SVerticalBox::Slot().FillHeight(
              1)[SNew(SWidgetSwitcher).WidgetIndex_Lambda([this] {
            return (int32)Page;
          }) + SWidgetSwitcher::Slot()[MakeProfile()] +
                 SWidgetSwitcher::Slot()[MakeCostume()] +
                 SWidgetSwitcher::Slot()[MakePowers()] +
                 SWidgetSwitcher::Slot()[SNew(SScrollBox) +
                                         SScrollBox::Slot()[SAssignNew(
                                             NemesisBox, SVerticalBox)]] +
                 SWidgetSwitcher::Slot()[SNew(SScrollBox) +
                                         SScrollBox::Slot()[SAssignNew(
                                             DatabaseBox, SVerticalBox)]]],
      FMargin(26, 22));
}

// ---- hero fit / animation test toolbar (always grounded on pedestal)
TSharedRef<SWidget> SCoHTerminal::MakeAnimTestBar() {
  struct FAnimBtn {
    const TCHAR *Label;
    const TCHAR *Key;
    bool bIsReset;
  };
  static const FAnimBtn Buttons[] = {
      {TEXT("AUTO IDLE"), TEXT("Auto"), false},
      {TEXT("IDLE"), TEXT("Idle"), false},
      {TEXT("COMBAT"), TEXT("Combat"), false},
      {TEXT("RUN"), TEXT("Run"), false},
      {TEXT("T-POSE"), TEXT("TPose"), false},
      {TEXT("JUMP"), TEXT("Jump"), false},
      {TEXT("PUNCH"), TEXT("Punch"), false},
      {TEXT("KICK"), TEXT("Kick"), false},
      {TEXT("FLEX"), TEXT("Flex"), false},
      {TEXT("RESET"), TEXT("Reset"), true},
  };

  TSharedRef<SUniformGridPanel> Grid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2.f));
  for (int32 i = 0; i < UE_ARRAY_COUNT(Buttons); ++i) {
    const FName AnimKey(Buttons[i].Key);
    const bool bIsReset = Buttons[i].bIsReset;
    Grid->AddSlot(i % 5, i / 5)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Buttons[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, AnimKey, bIsReset] {
              if (bIsReset)
                return FSlateColor(HQ::Gold());
              const ACoHHeroCharacter *H = Hero();
              const bool bActive = H && H->ShowcaseAnimMode() == AnimKey;
              return FSlateColor(bActive ? FLinearColor::White : HQ::Ink());
            }),
        TAttribute<bool>::CreateLambda([this, AnimKey, bIsReset] {
          if (bIsReset)
            return false;
          const ACoHHeroCharacter *H = Hero();
          return H && H->ShowcaseAnimMode() == AnimKey;
        }),
        FOnClicked::CreateLambda([this, AnimKey] {
          if (F.IsValid())
            if (ACoHHeroStage *St = F->Stage())
              St->PlayTestAnim(AnimKey);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.42f), HQ::Gold(.95f), 4.f, 1.f),
        bIsReset ? HQ::Box(HQ::C(0x1c1708, .78f), HQ::Gold(.55f), 4.f, 1.f)
                 : HQ::Box(HQ::C(0x0b162a, .70f), HQ::Sky(.22f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.22f), HQ::Sky(.55f), 4.f, 1.f), FMargin(4, 5))];
  }

  // Compact stage utility row: Camera Focus Presets + Lighting + Live Cloth
  // Wind
  const TCHAR *CamLabels[] = {TEXT("FULL"), TEXT("FACE"), TEXT("TORSO"),
                              TEXT("LEGS"), TEXT("BACK")};
  TSharedRef<SHorizontalBox> StageRow = SNew(SHorizontalBox);
  for (int32 ci = 0; ci < 5; ++ci) {
    StageRow->AddSlot().AutoWidth().Padding(0, 0, 3, 0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(CamLabels[ci]))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, ci] {
          const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
          return St && St->CameraPresetIndex() == ci;
        }),
        FOnClicked::CreateLambda([this, ci] {
          if (F.IsValid())
            if (ACoHHeroStage *St = F->Stage())
              St->SetCameraPreset(ci);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.42f), HQ::Sky(.95f), 3.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 3.f, 1.f),
        HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 3.f, 1.f), FMargin(7, 4))];
  }
  StageRow->AddSlot().FillWidth(1);
  StageRow->AddSlot().AutoWidth().Padding(0, 0, 4, 0)[HQ::Selectable(
      SNew(STextBlock)
          .Font(HQ::Label(9))
          .ColorAndOpacity(FSlateColor(HQ::Ink()))
          .Text_Lambda([this] {
            const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
            const int32 L = St ? St->LightingPresetIndex() : 0;
            return FText::FromString(L == 1   ? TEXT("LIGHT: STUDIO")
                                     : L == 2 ? TEXT("LIGHT: GLOW")
                                              : TEXT("LIGHT: HQ"));
          }),
      TAttribute<bool>::CreateLambda([this] {
        const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
        return St && St->LightingPresetIndex() != 0;
      }),
      FOnClicked::CreateLambda([this] {
        if (F.IsValid())
          if (ACoHHeroStage *St = F->Stage())
            St->SetLightingPreset((St->LightingPresetIndex() + 1) % 3);
        return FReply::Handled();
      }),
      HQ::Box(HQ::Blue(.38f), HQ::Sky(.85f), 3.f, 1.f),
      HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 3.f, 1.f),
      HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 3.f, 1.f), FMargin(7, 4))];
  StageRow->AddSlot().AutoWidth()[HQ::Selectable(
      SNew(STextBlock)
          .Font(HQ::Label(9))
          .ColorAndOpacity_Lambda([this] {
            const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
            return FSlateColor((St && St->WindPresetIndex() > 0) ? HQ::Gold()
                                                                 : HQ::Ink());
          })
          .Text_Lambda([this] {
            const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
            const int32 W = St ? St->WindPresetIndex() : 0;
            return FText::FromString(W == 2   ? TEXT("WIND: GALE")
                                     : W == 1 ? TEXT("WIND: BREEZE")
                                              : TEXT("WIND: OFF"));
          }),
      TAttribute<bool>::CreateLambda([this] {
        const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
        return St && St->WindPresetIndex() > 0;
      }),
      FOnClicked::CreateLambda([this] {
        if (F.IsValid())
          if (ACoHHeroStage *St = F->Stage())
            St->SetWindPreset((St->WindPresetIndex() + 1) % 3);
        return FReply::Handled();
      }),
      HQ::Box(HQ::C(0x16293d, .85f), HQ::Gold(.9f), 3.f, 1.f),
      HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 3.f, 1.f),
      HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 3.f, 1.f), FMargin(7, 4))];

  return SNew(SBorder)
      .Visibility_Lambda([this] {
        return (Page == EPage::Profile || Page == EPage::Costume ||
                Page == EPage::Powers)
                   ? EVisibility::Visible
                   : EVisibility::Collapsed;
      })
      .BorderImage(HQ::Box(HQ::C(0x071122, .72f), HQ::Sky(.24f), 6.f, 1.f))
      .Padding(FMargin(
          8,
          6))[SNew(SVerticalBox) +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 0, 0,
                  5)[SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().FillWidth(1).VAlign(
                         VAlign_Center)[HQ::Text(TEXT("POSE & FIT TEST"),
                                                 HQ::Label(10), HQ::Sky())] +
                     SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                         [SNew(STextBlock)
                              .Font(HQ::Label(10))
                              .ColorAndOpacity(FSlateColor(HQ::Muted()))
                              .Text_Lambda([this] {
                                const ACoHHeroCharacter *H = Hero();
                                const FName M = H ? H->ShowcaseAnimMode()
                                                  : FName(TEXT("Auto"));
                                if (M == TEXT("Auto"))
                                  return FText::FromString(
                                      TEXT("CYCLING GROUNDED IDLES"));
                                if (M == TEXT("Idle"))
                                  return FText::FromString(
                                      TEXT("LOOPING IDLE"));
                                if (M == TEXT("Combat"))
                                  return FText::FromString(
                                      TEXT("LOOPING COMBAT READY"));
                                if (M == TEXT("Run"))
                                  return FText::FromString(TEXT("LOOPING RUN"));
                                if (M == TEXT("TPose"))
                                  return FText::FromString(
                                      TEXT("BIND / T-POSE"));
                                return FText::FromString(
                                    FString::Printf(TEXT("PLAYING %s"),
                                                    *M.ToString().ToUpper()));
                              })]] +
              SVerticalBox::Slot().AutoHeight()[Grid] +
              SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)[StageRow]];
}

// ---- profile
TSharedRef<SWidget> SCoHTerminal::MakeProfile() {
  auto Stat = [this](const FString &Name,
                     TFunction<FString(const ACoHHeroCharacter &)> Value) {
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot().FillWidth(
               1)[HQ::Text(Name, HQ::Body(16), HQ::Muted())] +
           SHorizontalBox::Slot()
               .AutoWidth()[SNew(STextBlock)
                                .Font(HQ::Bold(16))
                                .ColorAndOpacity(FSlateColor(HQ::Ink()))
                                .Text_Lambda([this, Value] {
                                  const ACoHHeroCharacter *H = Hero();
                                  return FText::FromString(
                                      H && H->Powers ? Value(*H)
                                                     : FString(TEXT("-")));
                                })];
  };

  TSharedRef<SWidget> XPBar =
      SNew(SCoHCanvas)
          .Size(FVector2D(100, 10))
          .Painter([this](const FGeometry &G, FSlateWindowElementList &Out,
                          int32 L, double) {
            const FVector2f S = FVector2f(G.GetLocalSize());
            HQ::Rect(Out, L, G, FVector2f::ZeroVector, S,
                     HQ::Box(HQ::C(0x0a1830, .9f), HQ::Sky(.3f), 5.f, 1.f),
                     FLinearColor::White);
            const ACoHHeroCharacter *H = Hero();
            if (!H || !H->Progress || !H->Progress->bHasRecord)
              return;
            int32 Into = 0, Span = 1;
            H->Progress->XPBar(Into, Span);
            const float T =
                Span > 0 ? FMath::Clamp((float)Into / Span, 0.f, 1.f) : 1.f;
            if (T > 0.f)
              HQ::Rect(Out, L + 1, G, FVector2f::ZeroVector,
                       FVector2f(S.X * T, S.Y),
                       HQ::Box(HQ::Gold(), HQ::Clear(), 5.f, 0.f),
                       FLinearColor::White);
          });

  return SNew(SScrollBox) +
         SScrollBox::Slot()
             [SNew(SVerticalBox) +
              SVerticalBox::Slot()
                  .AutoHeight()[SNew(STextBlock)
                                    .Font(HQ::Title(34))
                                    .ColorAndOpacity(FSlateColor(HQ::Ink()))
                                    .Text_Lambda([this] {
                                      return FText::FromString(HeroName());
                                    })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4, 0, 0)[SNew(STextBlock)
                                  .Font(HQ::Body(16))
                                  .ColorAndOpacity(FSlateColor(HQ::Sky()))
                                  .Text_Lambda([this] {
                                    const ACoHHeroCharacter *H = Hero();
                                    if (!H || !H->Progress ||
                                        !H->Progress->bHasRecord)
                                      return FText::GetEmpty();
                                    FCoHHeroCard C;
                                    C.Primary = H->Progress->Hero.Primary;
                                    C.Secondary = H->Progress->Hero.Secondary;
                                    return FText::FromString(C.SetsLine());
                                  })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 22, 0,
                  8)[SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().FillWidth(1)[HQ::Text(
                         TEXT("EXPERIENCE"), HQ::Label(12), HQ::Muted())] +
                     SHorizontalBox::Slot().AutoWidth()
                         [SNew(STextBlock)
                              .Font(HQ::Label(12))
                              .ColorAndOpacity(FSlateColor(HQ::Gold()))
                              .Text_Lambda([this] {
                                const ACoHHeroCharacter *H = Hero();
                                if (!H || !H->Progress ||
                                    !H->Progress->bHasRecord)
                                  return FText::GetEmpty();
                                int32 Into = 0, Span = 0;
                                H->Progress->XPBar(Into, Span);
                                return FText::FromString(FString::Printf(
                                    TEXT("%d / %d TO LEVEL %d"), Into, Span,
                                    H->Progress->Hero.Level + 1));
                              })]] +
              SVerticalBox::Slot().AutoHeight()[XPBar] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 8, 0,
                  0)[SNew(STextBlock)
                         .Font(HQ::Body(14))
                         .ColorAndOpacity(FSlateColor(HQ::Muted()))
                         .Text_Lambda([this] {
                           const ACoHHeroCharacter *H = Hero();
                           if (!H || !H->Progress || !H->Progress->bHasRecord)
                             return FText::GetEmpty();
                           const int32 Open = H->Progress->PicksOpen();
                           FString S =
                               Open > 0
                                   ? FString::Printf(
                                         TEXT("%d power pick%s waiting: choose "
                                              "in game with P"),
                                         Open, Open == 1 ? TEXT("") : TEXT("s"))
                                   : FString(TEXT("No power picks waiting"));
                           if (H->Progress->CanTrain())
                             S += TEXT("  |  Ready to train (L in game)");
                           return FText::FromString(S);
                         })] +
              SVerticalBox::Slot().AutoHeight().Padding(0, 26, 0, 10)[HQ::Text(
                  TEXT("ATTRIBUTES"), HQ::Label(12), HQ::Sky())] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Health"),
                             [](const ACoHHeroCharacter &H) {
                               return FString::Printf(TEXT("%.0f"),
                                                      H.Powers->MaxHealth);
                             })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Endurance"),
                             [](const ACoHHeroCharacter &H) {
                               return FString::Printf(TEXT("%.0f"),
                                                      H.Powers->MaxEndurance);
                             })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Regeneration"),
                             [](const ACoHHeroCharacter &H) {
                               return FString::Printf(
                                   TEXT("%.1f HP / s"),
                                   H.Powers->RegenPerSecond());
                             })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Recovery"),
                             [](const ACoHHeroCharacter &H) {
                               return FString::Printf(
                                   TEXT("%.1f End / s"),
                                   H.Powers->RecoveryPerSecond());
                             })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Influence"),
                             [](const ACoHHeroCharacter &H) {
                               return H.Progress
                                          ? FString::FormatAsNumber(
                                                H.Progress->Hero.Influence)
                                          : FString();
                             })] +
              SVerticalBox::Slot().AutoHeight().Padding(
                  0, 4)[Stat(TEXT("Debt"), [](const ACoHHeroCharacter &H) {
                return H.Progress
                           ? FString::FormatAsNumber(H.Progress->Hero.Debt)
                           : FString();
              })]];
}

// ---- costume (3-layer CoH Creator: MetaHuman Body + Hair + Suit Style + 3D
// Gear + Mutable)
namespace {
struct FGearColor {
  const TCHAR *Name;
  FLinearColor Color;
};
const FGearColor GearPalette[] = {
    {TEXT("Cobalt"), FLinearColor(0.08f, 0.28f, 0.85f, 1.f)},
    {TEXT("Crimson"), FLinearColor(0.78f, 0.08f, 0.12f, 1.f)},
    {TEXT("Emerald"), FLinearColor(0.08f, 0.58f, 0.22f, 1.f)},
    {TEXT("Gold"), FLinearColor(0.95f, 0.72f, 0.12f, 1.f)},
    {TEXT("Onyx"), FLinearColor(0.06f, 0.08f, 0.12f, 1.f)},
    {TEXT("Silver"), FLinearColor(0.78f, 0.82f, 0.88f, 1.f)},
    {TEXT("Violet"), FLinearColor(0.45f, 0.14f, 0.82f, 1.f)},
    {TEXT("Cyan"), FLinearColor(0.14f, 0.76f, 0.98f, 1.f)},
};

const FGearColor SkinPalette[] = {
    {TEXT("HD Match"), FLinearColor(0.407f, 0.231f, 0.165f, 1.f)},
    {TEXT("Porcelain"), FLinearColor(0.95f, 0.82f, 0.74f, 1.f)},
    {TEXT("Fair"), FLinearColor(0.90f, 0.72f, 0.62f, 1.f)},
    {TEXT("Light Warm"), FLinearColor(0.84f, 0.64f, 0.52f, 1.f)},
    {TEXT("Golden Olive"), FLinearColor(0.75f, 0.57f, 0.40f, 1.f)},
    {TEXT("Warm Tan"), FLinearColor(0.70f, 0.49f, 0.36f, 1.f)},
    {TEXT("Bronze"), FLinearColor(0.60f, 0.41f, 0.29f, 1.f)},
    {TEXT("Caramel"), FLinearColor(0.55f, 0.36f, 0.24f, 1.f)},
    {TEXT("Chestnut"), FLinearColor(0.45f, 0.29f, 0.20f, 1.f)},
    {TEXT("Deep Brown"), FLinearColor(0.30f, 0.19f, 0.14f, 1.f)},
    {TEXT("Rich Ebony"), FLinearColor(0.18f, 0.12f, 0.09f, 1.f)},
    {TEXT("Frost Blue"), FLinearColor(0.56f, 0.76f, 0.96f, 1.f)},
    {TEXT("Crimson"), FLinearColor(0.78f, 0.24f, 0.22f, 1.f)},
    {TEXT("Emerald"), FLinearColor(0.32f, 0.72f, 0.44f, 1.f)},
    {TEXT("Alien Slate"), FLinearColor(0.42f, 0.48f, 0.54f, 1.f)},
};

const FGearColor HairPalette[] = {
    {TEXT("Obsidian"), FLinearColor(0.03f, 0.03f, 0.04f, 1.f)},
    {TEXT("Espresso"), FLinearColor(0.14f, 0.08f, 0.05f, 1.f)},
    {TEXT("Auburn"), FLinearColor(0.45f, 0.14f, 0.07f, 1.f)},
    {TEXT("Blonde"), FLinearColor(0.86f, 0.70f, 0.34f, 1.f)},
    {TEXT("Silver"), FLinearColor(0.76f, 0.80f, 0.86f, 1.f)},
    {TEXT("Crimson"), FLinearColor(0.80f, 0.10f, 0.14f, 1.f)},
    {TEXT("Cobalt"), FLinearColor(0.10f, 0.36f, 0.92f, 1.f)},
    {TEXT("Neon Cyan"), FLinearColor(0.12f, 0.85f, 0.98f, 1.f)},
};

struct FGroomOption {
  const TCHAR *Label;
  const TCHAR *Asset;
};
const FGroomOption HairOptions[] = {
    {TEXT("BALD"), TEXT("")},
    {TEXT("BUZZ CUT"), TEXT("Hair_S_BuzzCut")},
    {TEXT("CLEAN"), TEXT("Hair_S_Clean")},
    {TEXT("SLICK BACK"), TEXT("Hair_S_SlickBack")},
    {TEXT("CASUAL"), TEXT("Hair_S_Casual")},
    {TEXT("MESSY"), TEXT("Hair_S_Messy")},
    {TEXT("AFRO FADE"), TEXT("Hair_S_AfroFade")},
    {TEXT("CORNROWS"), TEXT("Hair_S_Cornrows")},
    {TEXT("PONYTAIL"), TEXT("Hair_S_LowPonytail")},
    {TEXT("PIXIE"), TEXT("Hair_S_Pixie")},
    {TEXT("MOHAWK"), TEXT("Hair_M_Mohawk")},
    {TEXT("LAYERED"), TEXT("Hair_M_Layered")},
    {TEXT("BOB STRAIGHT"), TEXT("Hair_M_BobStraight")},
    {TEXT("LONG STRAIGHT"), TEXT("Hair_L_Straight")},
    {TEXT("AFRO CURLY"), TEXT("Hair_L_AfroCurly")},
};

const FGroomOption BeardOptions[] = {
    {TEXT("NONE"), TEXT("")},
    {TEXT("LIGHT STUBBLE"), TEXT("Beard_S_Stubble")},
    {TEXT("HEAVY STUBBLE"), TEXT("Beard_M_Stubble")},
    {TEXT("SHORT BEARD"), TEXT("Beard_S_Full")},
    {TEXT("FULL BEARD"), TEXT("Beard_L_Full")},
    {TEXT("CHOPS"), TEXT("Beard_M_MuttonChops")},
    {TEXT("GOATEE"), TEXT("Goatee_M_Pointed")},
    {TEXT("CHIN STRAP"), TEXT("Goatee_S_ChinStrap")},
};

FString GearSlotForId(const FString &Id) {
  if (Id.StartsWith(TEXT("custom:"), ESearchCase::IgnoreCase))
    return FCoHCustomMeshLoader::SlotForCustomFile(Id.Mid(7));
  const FString L = Id.ToLower();
  if (L.StartsWith(TEXT("helm_")) || L.StartsWith(TEXT("head_")) ||
      L.StartsWith(TEXT("tripo_head_")))
    return TEXT("head");
  if (L.StartsWith(TEXT("shld_")) || L.StartsWith(TEXT("shoulders_")) ||
      L.StartsWith(TEXT("tripo_shoulders_")))
    return TEXT("shoulders");
  if (L.StartsWith(TEXT("chest_")) || L.StartsWith(TEXT("tripo_chest_")))
    return TEXT("chest");
  if (L.StartsWith(TEXT("belt_")) || L.StartsWith(TEXT("tripo_belt_")))
    return TEXT("belt");
  if (L.StartsWith(TEXT("back_")) || L.StartsWith(TEXT("tripo_back_")))
    return TEXT("back");
  if (L.StartsWith(TEXT("bracer_")) || L.StartsWith(TEXT("glove_")) ||
      L.StartsWith(TEXT("forearms_")) || L.StartsWith(TEXT("tripo_forearms_")))
    return TEXT("forearms");
  if (L.StartsWith(TEXT("boot_")) || L.StartsWith(TEXT("boots_")) ||
      L.StartsWith(TEXT("tripo_boots_")))
    return TEXT("boots");
  if (L.StartsWith(TEXT("weapon_")))
    return TEXT("weapon");
  if (L.StartsWith(TEXT("accessory_")))
    return TEXT("accessory");
  return TEXT("chest");
}

FString PrettyGearId(const FString &Id) {
  if (Id.StartsWith(TEXT("custom:"), ESearchCase::IgnoreCase))
    return FCoHCustomMeshLoader::PrettyLabelForCustomFile(Id.Mid(7));
  FString S = Id;
  int32 U = INDEX_NONE;
  if (S.FindChar(TEXT('_'), U))
    S = S.Mid(U + 1);
  return S.Replace(TEXT("_"), TEXT(" ")).ToUpper();
}

template <int32 N>
TSharedRef<SHorizontalBox>
BuildSwatchRow(const FGearColor (&Palette)[N],
               TFunction<bool(const FLinearColor &)> IsSelected,
               TFunction<void(const FLinearColor &)> OnPick) {
  TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
  for (int32 i = 0; i < N; ++i) {
    const FLinearColor Col = Palette[i].Color;
    Row->AddSlot().FillWidth(1).Padding(
        0, 0, i == N - 1 ? 0 : 4, 0)[SNew(SBox).HeightOverride(26).ToolTipText(
        FText::FromString(Palette[i].Name))[HQ::Selectable(
        SNew(SBorder).BorderImage(HQ::Box(Col, HQ::Clear(), 3.f, 0.f)),
        TAttribute<bool>::CreateLambda(
            [IsSelected, Col] { return IsSelected(Col); }),
        FOnClicked::CreateLambda([OnPick, Col] {
          OnPick(Col);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Clear(), HQ::Gold(), 4.f, 2.f),
        HQ::Box(HQ::Clear(), HQ::Sky(.25f), 4.f, 1.f),
        HQ::Box(HQ::Clear(), FLinearColor::White, 4.f, 1.5f), FMargin(2))]];
  }
  return Row;
}
} // namespace

TSharedRef<SWidget> SCoHTerminal::MakeCostume() {
  auto ApplyBaseModel = [this](const FString &Mode) {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return;
    H->Progress->Hero.Costume.bEnabled = true;
    H->Progress->Hero.Costume.BaseModel = Mode;
    if (Mode.Equals(TEXT("CustomBody"), ESearchCase::IgnoreCase)) {
      if (H->Progress->Hero.Costume.BodyType.IsEmpty() &&
          CachedCustomBodies.Num() > 0) {
        H->Progress->Hero.Costume.BodyType = CachedCustomBodies[0];
      }
      if (H->Progress->Hero.Costume.SuitStyle <= 0) {
        H->Progress->Hero.Costume.SuitStyle = 1;
      }
    }
    if (Mode.Equals(TEXT("Mutable"), ESearchCase::IgnoreCase)) {
      if (H->Progress->Hero.Costume.MutableAsset.IsEmpty()) {
        H->Progress->Hero.Costume.MutableAsset =
            TEXT("/Game/CoH/HeroCreator/CO_CoHMale");
        FLinearColor Matched;
        if (UCoHGameRules::TryGetMatchedSkinToneForHead(
                TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01"),
                Matched)) {
          H->Progress->Hero.Costume.SkinTone = Matched;
        }
      }
      if (H->Progress->Hero.Costume.SuitStyle <= 0) {
        H->Progress->Hero.Costume.SuitStyle = 1;
      }
    }
    if (Mode.Equals(TEXT("CoHModular"), ESearchCase::IgnoreCase) &&
        H->Progress->Hero.Costume.ClassicParts.IsEmpty()) {
      if (const UCoHGameRules *R =
              F.IsValid() ? F->GetGameInstance()->GetSubsystem<UCoHGameRules>()
                          : nullptr) {
        const FString Body = H->Progress->Hero.Costume.CoHBody.IsEmpty()
                                 ? TEXT("male")
                                 : H->Progress->Hero.Costume.CoHBody;
        R->PopulateDefaultClassicCostume(H->Progress->Hero.Costume, Body);
      }
    }
    H->RefreshBodyAndCostume();
    NormalizeCostumeSubTab();
    RebuildCostume();
    bCostumeChanged = true;
  };

  auto IsModularActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    return H && H->Progress &&
           H->Progress->Hero.Costume.BaseModel.Equals(TEXT("CoHModular"),
                                                      ESearchCase::IgnoreCase);
  };
  auto IsMetaHumanActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    return H && H->Progress &&
           H->Progress->Hero.Costume.BaseModel.Equals(TEXT("MetaHuman"),
                                                      ESearchCase::IgnoreCase);
  };
  auto IsCustomBodyActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    return H && H->Progress &&
           H->Progress->Hero.Costume.BaseModel.Equals(TEXT("CustomBody"),
                                                      ESearchCase::IgnoreCase);
  };
  auto IsMutableActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    return H && H->Progress &&
           H->Progress->Hero.Costume.BaseModel.Equals(TEXT("Mutable"),
                                                      ESearchCase::IgnoreCase);
  };
  auto IsCoHMutableActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress ||
        !H->Progress->Hero.Costume.BaseModel.Equals(TEXT("Mutable"),
                                                    ESearchCase::IgnoreCase))
      return false;
    const FString &MA = H->Progress->Hero.Costume.MutableAsset;
    return MA.IsEmpty() || !MA.Contains(TEXT("CO_CoHHero"), ESearchCase::IgnoreCase);
  };
  auto IsClassicActive = [this]() -> bool {
    const ACoHHeroCharacter *H = Hero();
    return !H || !H->Progress || H->Progress->Hero.Costume.BaseModel.IsEmpty();
  };

  auto MakeSubTabBtn = [this](TAttribute<FText> LabelAttr, int32 Idx,
                              bool bAutoFaceZoom) {
    return HQ::Selectable(
        SNew(STextBlock)
            .Text(LabelAttr)
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, Idx] {
              return FSlateColor(CostumeSubTab == Idx ? FLinearColor::White
                                                      : HQ::Muted());
            }),
        TAttribute<bool>::CreateLambda(
            [this, Idx] { return CostumeSubTab == Idx; }),
        FOnClicked::CreateLambda([this, Idx, bAutoFaceZoom] {
          CostumeSubTab = Idx;
          if (F.IsValid())
            if (ACoHHeroStage *St = F->Stage())
              St->SetCameraFocus(bAutoFaceZoom);
          RebuildCostume();
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.42f), HQ::Gold(), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(10, 6));
  };

  TSharedRef<SHorizontalBox> SubTabBar =
      SNew(SHorizontalBox) +
      SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4,
                                                 0)[SNew(SBox).MinDesiredWidth(
          74)[MakeSubTabBtn(TAttribute<FText>::CreateLambda(
                                [] { return FText::FromString(TEXT("BODY")); }),
                            0, false)]] +
      SHorizontalBox::Slot()
          .AutoWidth()[SNew(SBox)
                           .Padding(FMargin(0, 0, 4, 0))
                           .MinDesiredWidth(92)
                           .Visibility_Lambda([IsMetaHumanActive] {
                             return IsMetaHumanActive()
                                        ? EVisibility::Visible
                                        : EVisibility::Collapsed;
                           })[MakeSubTabBtn(TAttribute<FText>::CreateLambda([] {
                                              return FText::FromString(
                                                  TEXT("FACE & HAIR"));
                                            }),
                                            1, true)]] +
      SHorizontalBox::Slot()
          .AutoWidth()[SNew(SBox)
                           .Padding(FMargin(0, 0, 4, 0))
                           .MinDesiredWidth(92)
                           .Visibility_Lambda([IsClassicActive] {
                             return IsClassicActive() ? EVisibility::Collapsed
                                                      : EVisibility::Visible;
                           })[MakeSubTabBtn(TAttribute<FText>::
                                                CreateLambda([IsModularActive] {
                                                  return FText::FromString(
                                                      IsModularActive()
                                                          ? TEXT("COH PARTS")
                                                          : TEXT("SUIT STYLE"));
                                                }),
                                            2, false)]] +
      SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6,
                                                 0)[SNew(SBox).MinDesiredWidth(
          78)[MakeSubTabBtn(TAttribute<FText>::CreateLambda([] {
                              return FText::FromString(TEXT("3D GEAR"));
                            }),
                            3, false)]] +
      SHorizontalBox::Slot().FillWidth(1) +
      SHorizontalBox::Slot().AutoWidth()[HQ::ButtonT(
          TAttribute<FText>::CreateLambda([this] {
            const ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr;
            return FText::FromString((St && St->IsFaceFocus())
                                         ? TEXT("FULL BODY")
                                         : TEXT("FACE ZOOM"));
          }),
          HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
            if (F.IsValid())
              if (ACoHHeroStage *St = F->Stage())
                St->SetCameraFocus(!St->IsFaceFocus());
            return FReply::Handled();
          }),
          true, 10.f, 28.f)];

  // ---- Sub-Tab 0: BODY ----
  struct FModelOpt {
    const TCHAR *Label;
    const TCHAR *Id;
  };
  static const FModelOpt Models[] = {
      {TEXT("CLASSIC COH"), TEXT("CoHModular")},
      {TEXT("MUTABLE HERO"), TEXT("Mutable")},
      {TEXT("CUSTOM BODY"), TEXT("CustomBody")},
  };
  TSharedRef<SUniformGridPanel> ModelGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < UE_ARRAY_COUNT(Models); ++i) {
    const FString ModeId = Models[i].Id;
    ModelGrid->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Models[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, ModeId] {
              const ACoHHeroCharacter *H = Hero();
              const FString Cur = (H && H->Progress)
                                      ? H->Progress->Hero.Costume.BaseModel
                                      : FString();
              return FSlateColor(Cur.Equals(ModeId, ESearchCase::IgnoreCase)
                                     ? FLinearColor::White
                                     : HQ::Ink());
            }),
        TAttribute<bool>::CreateLambda([this, ModeId] {
          const ACoHHeroCharacter *H = Hero();
          const FString Cur = (H && H->Progress)
                                  ? H->Progress->Hero.Costume.BaseModel
                                  : FString();
          return Cur.Equals(ModeId, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([ApplyBaseModel, ModeId] {
          ApplyBaseModel(ModeId);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  struct FMorphWeightInit {
    const TCHAR *Key;
    float Weight;
  };
  struct FBuildOpt {
    const TCHAR *Name;
    float Bulk;
    float Scale;
    float Physique;
    TArray<FMorphWeightInit> Morphs;
  };
  static const TCHAR *BodyMorphKeys[] = {
      TEXT("Shoulders_Width"), TEXT("Delts_Mass"),
      TEXT("Traps_Mass"),      TEXT("Neck_Thickness"),
      TEXT("Chest_Pecs"),      TEXT("Bust_Volume"),
      TEXT("Lats_Width"),      TEXT("Upper_Back"),
      TEXT("Biceps_Mass"),     TEXT("Triceps_Mass"),
      TEXT("Forearms_Mass"),   TEXT("Waist_Slim"),
      TEXT("Abs_Definition"),  TEXT("Belly_Mass"),
      TEXT("Hips_Width"),      TEXT("Glutes_Mass"),
      TEXT("Thighs_Mass"),     TEXT("Calves_Mass"),
      TEXT("Muscular"),        TEXT("Colossus"),
      TEXT("Heroic_VTaper"),   TEXT("Slim"),
      TEXT("Heavy_Brawler"),   TEXT("Athletic_Tone")};
  static const TCHAR *FaceMorphKeys[] = {
      TEXT("Face_Width"),      TEXT("Face_Slim"),    TEXT("Jaw_Width"),
      TEXT("Jaw_Square"),      TEXT("Chin_Length"),  TEXT("Chin_Prominence"),
      TEXT("Cheekbones_High"), TEXT("Cheeks_Full"),  TEXT("Cheeks_Hollow"),
      TEXT("Brow_Ridge"),      TEXT("Nose_Length"),  TEXT("Nose_Width"),
      TEXT("Nose_Bridge"),     TEXT("Lips_Fullness")};
  static const TArray<FBuildOpt> Builds = {
      {TEXT("SLIM"),
       0.96f,
       0.98f,
       -0.30f,
       {{TEXT("Slim"), 0.85f}, {TEXT("Waist_Slim"), 0.45f}}},
      {TEXT("ATHLETIC"),
       1.00f,
       1.00f,
       0.25f,
       {{TEXT("Athletic_Tone"), 0.65f}, {TEXT("Heroic_VTaper"), 0.25f}}},
      {TEXT("HEROIC"),
       1.03f,
       1.04f,
       0.60f,
       {{TEXT("Heroic_VTaper"), 0.80f}, {TEXT("Muscular"), 0.50f}}},
      {TEXT("MUSCULAR"),
       1.05f,
       1.06f,
       0.90f,
       {{TEXT("Muscular"), 0.95f}, {TEXT("Abs_Definition"), 0.35f}}},
      {TEXT("COLOSSUS"), 1.00f, 1.15f, 1.00f, {{TEXT("Colossus"), 1.00f}}},
      {TEXT("BRAWLER"), 1.06f, 1.08f, 0.75f, {{TEXT("Heavy_Brawler"), 0.90f}}},
  };
  TSharedRef<SUniformGridPanel> BuildGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < Builds.Num(); ++i) {
    const FBuildOpt B = Builds[i];
    BuildGrid->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(B.Name))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, B] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.BuildPreset.Equals(
                     B.Name, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, B] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord)
            return FReply::Handled();
          FCoHCostume &Cos = H->Progress->Hero.Costume;
          Cos.bEnabled = true;
          Cos.BuildPreset = B.Name;
          Cos.BodyBulk = B.Bulk;
          Cos.BodyScale = B.Scale;
          Cos.ScalePhysique = B.Physique;
          for (const TCHAR *K : BodyMorphKeys)
            Cos.RemoveMorphWeight(K);
          for (const FMorphWeightInit &M : B.Morphs)
            Cos.SetMorphWeight(M.Key, M.Weight);
          H->ApplyCostumeAppearance();
          bCostumeChanged = true;
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  auto MakeModernSlider =
      [this](
          const TCHAR *Label, float MinV, float MaxV, float DefaultV,
          TFunction<float(const FCoHCostume &)> GetFn,
          TFunction<void(FCoHCostume &, float)> SetFn) -> TSharedRef<SWidget> {
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(
                   96)[HQ::Text(Label, HQ::Label(10), HQ::Sky())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(MinV)
                    .MaxValue(MaxV)
                    .Value_Lambda([this, MinV, MaxV, DefaultV, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      return (H && H->Progress)
                                 ? FMath::Clamp(
                                       GetFn(H->Progress->Hero.Costume), MinV,
                                       MaxV)
                                 : DefaultV;
                    })
                    .OnValueChanged_Lambda([this, MinV, MaxV,
                                            SetFn](float Val) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        SetFn(H->Progress->Hero.Costume,
                              FMath::Clamp(Val, MinV, MaxV));
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.BuildPreset = TEXT("Custom");
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   46)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Ink()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, MinV, MaxV, DefaultV, GetFn] {
                             const ACoHHeroCharacter *H = Hero();
                             const float V =
                                 (H && H->Progress)
                                     ? FMath::Clamp(
                                           GetFn(H->Progress->Hero.Costume),
                                           MinV, MaxV)
                                     : DefaultV;
                             return FText::FromString(
                                 MinV < 0.f
                                     ? FString::Printf(TEXT("%+.2f"), V)
                                     : FString::Printf(TEXT("%.2fx"), V));
                           })]];
  };

  auto MakeMorphSlider = [this](const TCHAR *Label, const TCHAR *MorphKey,
                                float MinV = 0.f,
                                float MaxV = 1.f) -> TSharedRef<SWidget> {
    const FString KeyStr(MorphKey);
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(
                   98)[HQ::Text(Label, HQ::Label(10), HQ::Ink())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(MinV)
                    .MaxValue(MaxV)
                    .Value_Lambda([this, KeyStr, MinV, MaxV] {
                      const ACoHHeroCharacter *H = Hero();
                      return (H && H->Progress)
                                 ? FMath::Clamp(
                                       H->Progress->Hero.Costume.GetMorphWeight(
                                           KeyStr),
                                       MinV, MaxV)
                                 : 0.f;
                    })
                    .OnValueChanged_Lambda([this, KeyStr, MinV,
                                            MaxV](float Val) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        const float Clamped = FMath::Clamp(Val, MinV, MaxV);
                        if (FMath::Abs(Clamped) < 0.005f)
                          H->Progress->Hero.Costume.RemoveMorphWeight(KeyStr);
                        else
                          H->Progress->Hero.Costume.SetMorphWeight(KeyStr,
                                                                   Clamped);
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   42)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Sky()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, KeyStr, MinV, MaxV] {
                             const ACoHHeroCharacter *H = Hero();
                             const float V =
                                 (H && H->Progress)
                                     ? FMath::Clamp(H->Progress->Hero.Costume
                                                        .GetMorphWeight(KeyStr),
                                                    MinV, MaxV)
                                     : 0.f;
                             return FText::FromString(FString::Printf(
                                 TEXT("%d%%"), FMath::RoundToInt(V * 100.f)));
                           })]];
  };

  // Original CoH Body Type + Presets + 9 Proportions + Skin Palette
  const UCoHGameRules *RulesPtr =
      F.IsValid() ? F->GetGameInstance()->GetSubsystem<UCoHGameRules>()
                  : nullptr;
  struct FCoHBodyChoice {
    const TCHAR *Id;
    const TCHAR *Label;
  };
  static const FCoHBodyChoice CoHBodies[] = {{TEXT("male"), TEXT("MALE")},
                                             {TEXT("fem"), TEXT("FEMALE")},
                                             {TEXT("huge"), TEXT("HUGE")}};
  TSharedRef<SHorizontalBox> CoHBodyRow = SNew(SHorizontalBox);
  for (int32 i = 0; i < 3; ++i) {
    const FString BId = CoHBodies[i].Id;
    CoHBodyRow->AddSlot().FillWidth(1).Padding(
        i == 0 ? 0 : 2, 0, i == 2 ? 0 : 2, 0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(CoHBodies[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, BId] {
          const ACoHHeroCharacter *H = Hero();
          const FString Cur =
              (H && H->Progress && !H->Progress->Hero.Costume.CoHBody.IsEmpty())
                  ? H->Progress->Hero.Costume.CoHBody
                  : TEXT("male");
          return Cur.Equals(BId, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, BId, RulesPtr] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            if (RulesPtr)
              RulesPtr->PopulateDefaultClassicCostume(H->Progress->Hero.Costume,
                                                      BId);
            else {
              H->Progress->Hero.Costume.BaseModel = TEXT("CoHModular");
              H->Progress->Hero.Costume.CoHBody = BId;
            }
            H->RefreshBodyAndCostume();
            RebuildCostume();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  static const TCHAR *CoHPresetNames[] = {TEXT("Average"), TEXT("Slim"),
                                          TEXT("Athletic"), TEXT("Heavy")};
  TSharedRef<SHorizontalBox> CoHPresetRow = SNew(SHorizontalBox);
  for (int32 i = 0; i < 4; ++i) {
    const FString PName = CoHPresetNames[i];
    CoHPresetRow->AddSlot().FillWidth(1).Padding(
        i == 0 ? 0 : 2, 0, i == 3 ? 0 : 2, 0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(PName.ToUpper()))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, PName] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.BuildPreset.Equals(
                     PName, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, PName, RulesPtr] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord || !RulesPtr)
            return FReply::Handled();
          FCoHCostume &Cos = H->Progress->Hero.Costume;
          const FString BodyKey =
              Cos.CoHBody.IsEmpty() ? TEXT("male") : Cos.CoHBody.ToLower();
          if (const FCoHClassicBodyCatalog *BC =
                  RulesPtr->ClassicCatalog().Bodies.Find(BodyKey)) {
            for (const FCoHClassicBodyPreset &P : BC->Presets) {
              if (P.Name.Equals(PName, ESearchCase::IgnoreCase)) {
                Cos.BuildPreset = P.Name;
                Cos.ScaleHeight = P.Global;
                Cos.ScalePhysique = P.Bone;
                Cos.ScaleHead = P.Head;
                Cos.ScaleChest = P.Chest;
                Cos.ScaleShoulders = P.Shoulder;
                Cos.ScaleWaist = P.Waist;
                Cos.ScaleHips = P.Hip;
                Cos.ScaleLegs = P.Leg;
                Cos.ScaleArms = P.Bone * 0.5f;
                H->ApplyCostumeAppearance();
                bCostumeChanged = true;
                break;
              }
            }
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  auto MakeScaleSlider =
      [this](
          const TCHAR *Label, TFunction<float(const FCoHCostume &)> GetFn,
          TFunction<void(FCoHCostume &, float)> SetFn) -> TSharedRef<SWidget> {
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(
                   86)[HQ::Text(Label, HQ::Label(10), HQ::Sky())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(-1.f)
                    .MaxValue(1.f)
                    .Value_Lambda([this, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      return (H && H->Progress)
                                 ? FMath::Clamp(
                                       (GetFn(H->Progress->Hero.Costume) +
                                        1.f) *
                                           0.5f,
                                       0.f, 1.f)
                                 : 0.5f;
                    })
                    .OnValueChanged_Lambda([this, SetFn](float NormVal) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        SetFn(H->Progress->Hero.Costume,
                              FMath::Clamp(NormVal * 2.f - 1.f, -1.f, 1.f));
                        H->Progress->Hero.Costume.BuildPreset = TEXT("Custom");
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   42)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Ink()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, GetFn] {
                             const ACoHHeroCharacter *H = Hero();
                             const float V =
                                 (H && H->Progress)
                                     ? GetFn(H->Progress->Hero.Costume)
                                     : 0.f;
                             return FText::FromString(
                                 FString::Printf(TEXT("%+.2f"), V));
                           })]];
  };
  // Note SSlider::MinValue/MaxValue directly works with -1..1; fix
  // Value_Lambda/OnValueChanged to direct -1..1:
  auto MakeDirectSlider =
      [this](
          const TCHAR *Label, TFunction<float(const FCoHCostume &)> GetFn,
          TFunction<void(FCoHCostume &, float)> SetFn) -> TSharedRef<SWidget> {
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(
                   86)[HQ::Text(Label, HQ::Label(10), HQ::Sky())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(-1.f)
                    .MaxValue(1.f)
                    .Value_Lambda([this, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      return (H && H->Progress)
                                 ? FMath::Clamp(
                                       GetFn(H->Progress->Hero.Costume), -1.f,
                                       1.f)
                                 : 0.f;
                    })
                    .OnValueChanged_Lambda([this, SetFn](float Val) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        SetFn(H->Progress->Hero.Costume,
                              FMath::Clamp(Val, -1.f, 1.f));
                        H->Progress->Hero.Costume.BuildPreset = TEXT("Custom");
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   42)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Ink()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, GetFn] {
                             const ACoHHeroCharacter *H = Hero();
                             const float V =
                                 (H && H->Progress)
                                     ? GetFn(H->Progress->Hero.Costume)
                                     : 0.f;
                             return FText::FromString(
                                 FString::Printf(TEXT("%+.2f"), V));
                           })]];
  };
  (void)MakeScaleSlider;

  TSharedRef<SUniformGridPanel> ClassicSkinGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  if (RulesPtr) {
    const TArray<FLinearColor> &SPal = RulesPtr->ClassicCatalog().SkinPalette;
    const int32 MaxS = FMath::Min(SPal.Num(), 40);
    for (int32 i = 0; i < MaxS; ++i) {
      const FLinearColor Col = SPal[i];
      ClassicSkinGrid->AddSlot(
          i % 10, i / 10)[SNew(SBox).HeightOverride(18)[HQ::Selectable(
          SNew(SBorder).BorderImage(HQ::Box(Col, HQ::Clear(), 2.f, 0.f)),
          TAttribute<bool>::CreateLambda([this, Col] {
            const ACoHHeroCharacter *H = Hero();
            return H && H->Progress &&
                   H->Progress->Hero.Costume.SkinTone.Equals(Col, 0.02f);
          }),
          FOnClicked::CreateLambda([this, Col] {
            if (ACoHHeroCharacter *H = Hero();
                H && H->Progress && H->Progress->bHasRecord) {
              FCoHCostume &Cos = H->Progress->Hero.Costume;
              Cos.SkinTone = Col;
              // Auto-switch non-tintable JPEG HD face textures to their Alpha=0
              // tintable twins so clicking any skin swatch immediately tints
              // BOTH head and bare skin body!
              for (FCoHClassicPart &P : Cos.ClassicParts) {
                if (P.PatternId.Equals(TEXT("HD_Male_Face_Natural"),
                                       ESearchCase::IgnoreCase)) {
                  P.PatternId = TEXT("HD_Male_Face_Tintable");
                } else if (P.PatternId.Equals(TEXT("HD_Fem_Face_Fair"),
                                              ESearchCase::IgnoreCase) ||
                           P.PatternId.Equals(TEXT("HD_Fem_Face_Warm"),
                                              ESearchCase::IgnoreCase)) {
                  P.PatternId = TEXT("HD_Fem_Face_Tintable");
                }
              }
              H->ApplyCostumeAppearance();
              bCostumeChanged = true;
            }
            return FReply::Handled();
          }),
          HQ::Box(HQ::Clear(), HQ::Gold(), 2.f, 2.f),
          HQ::Box(HQ::Clear(), HQ::Sky(.2f), 2.f, 1.f),
          HQ::Box(HQ::Clear(), FLinearColor::White, 2.f, 1.f), FMargin(1))]];
    }
  }

  SAssignNew(ClassicBodyBox, SVerticalBox).Visibility_Lambda([IsModularActive] {
    return IsModularActive() ? EVisibility::Visible : EVisibility::Collapsed;
  }) +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 12, 0,
          6)[HQ::Text(TEXT("COH BODY TYPE"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight()[CoHBodyRow] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 12, 0,
          6)[HQ::Text(TEXT("PHYSIQUE PRESET"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight()[CoHPresetRow] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 12, 0,
          6)[HQ::Text(TEXT("PROPORTION SLIDERS"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("HEIGHT"), [](const FCoHCostume &C) { return C.ScaleHeight; },
          [](FCoHCostume &C, float V) { C.ScaleHeight = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("PHYSIQUE"),
          [](const FCoHCostume &C) { return C.ScalePhysique; },
          [](FCoHCostume &C, float V) { C.ScalePhysique = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("HEAD"), [](const FCoHCostume &C) { return C.ScaleHead; },
          [](FCoHCostume &C, float V) { C.ScaleHead = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("SHOULDERS"),
          [](const FCoHCostume &C) { return C.ScaleShoulders; },
          [](FCoHCostume &C, float V) { C.ScaleShoulders = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("CHEST"), [](const FCoHCostume &C) { return C.ScaleChest; },
          [](FCoHCostume &C, float V) { C.ScaleChest = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("WAIST"), [](const FCoHCostume &C) { return C.ScaleWaist; },
          [](FCoHCostume &C, float V) { C.ScaleWaist = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("HIPS"), [](const FCoHCostume &C) { return C.ScaleHips; },
          [](FCoHCostume &C, float V) { C.ScaleHips = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("LEGS"), [](const FCoHCostume &C) { return C.ScaleLegs; },
          [](FCoHCostume &C, float V) { C.ScaleLegs = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
          TEXT("ARMS"), [](const FCoHCostume &C) { return C.ScaleArms; },
          [](FCoHCostume &C, float V) { C.ScaleArms = V; })] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 12, 0,
          6)[SNew(SHorizontalBox) +
             SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[HQ::Text(
                 TEXT("COH SKIN PALETTE"), HQ::Label(11), HQ::Sky())] +
             SHorizontalBox::Slot().AutoWidth().VAlign(
                 VAlign_Center)[HQ::Button(
                 TEXT("MATCH HEAD SKIN"), HQ::EBtn::Secondary,
                 FOnClicked::CreateLambda([this] {
                   ACoHHeroCharacter *H = Hero();
                   if (!H || !H->Progress || !H->Progress->bHasRecord)
                     return FReply::Handled();
                   FCoHCostume &Cos = H->Progress->Hero.Costume;
                   for (const FCoHClassicPart &P : Cos.ClassicParts) {
                     if (P.Slot.Equals(TEXT("Head"), ESearchCase::IgnoreCase)) {
                       FLinearColor Matched;
                       if (UCoHGameRules::TryGetMatchedSkinToneForHead(
                               P.PatternId, P.GeoId, Matched)) {
                         Cos.SkinTone = Matched;
                         H->ApplyCostumeAppearance();
                         bCostumeChanged = true;
                       }
                       break;
                     }
                   }
                   return FReply::Handled();
                 }),
                 true, 9.f, 22.f)]] +
      SVerticalBox::Slot().AutoHeight()[ClassicSkinGrid];

  struct FMorphSliderDef {
    const TCHAR *Label;
    const TCHAR *Key;
    float MinV;
    float MaxV;
  };
  auto MakeMorphGroupBox =
      [MakeMorphSlider](
          const TCHAR *Title,
          TArrayView<const FMorphSliderDef> Defs) -> TSharedRef<SWidget> {
    TSharedRef<SVerticalBox> Box =
        SNew(SVerticalBox) +
        SVerticalBox::Slot().AutoHeight().Padding(
            0, 12, 0, 4)[HQ::Text(Title, HQ::Label(11), HQ::Sky())];
    for (const FMorphSliderDef &D : Defs) {
      Box->AddSlot().AutoHeight().Padding(
          0, 2)[MakeMorphSlider(D.Label, D.Key, D.MinV, D.MaxV)];
    }
    return Box;
  };

  static const FMorphSliderDef ArchetypeMorphDefs[] = {
      {TEXT("MUSCULAR"), TEXT("Muscular"), 0.f, 1.3f},
      {TEXT("COLOSSUS"), TEXT("Colossus"), 0.f, 1.3f},
      {TEXT("HERO V-TAPER"), TEXT("Heroic_VTaper"), 0.f, 1.2f},
      {TEXT("SLIM / AGILE"), TEXT("Slim"), 0.f, 1.2f},
      {TEXT("HEAVY BRAWL"), TEXT("Heavy_Brawler"), 0.f, 1.2f},
      {TEXT("ATHLETIC DEF"), TEXT("Athletic_Tone"), 0.f, 1.2f},
  };
  static const FMorphSliderDef UpperBodyMorphDefs[] = {
      {TEXT("SHOULDERS"), TEXT("Shoulders_Width"), -0.3f, 1.4f},
      {TEXT("DELTOIDS"), TEXT("Delts_Mass"), -0.3f, 1.4f},
      {TEXT("TRAPS"), TEXT("Traps_Mass"), -0.3f, 1.4f},
      {TEXT("NECK THICK"), TEXT("Neck_Thickness"), -0.3f, 1.4f},
      {TEXT("CHEST / PECS"), TEXT("Chest_Pecs"), -0.3f, 1.4f},
      {TEXT("BUST VOLUME"), TEXT("Bust_Volume"), -0.3f, 1.4f},
      {TEXT("LATS WINGS"), TEXT("Lats_Width"), -0.3f, 1.4f},
      {TEXT("UPPER BACK"), TEXT("Upper_Back"), -0.3f, 1.4f},
  };
  static const FMorphSliderDef ArmsCoreMorphDefs[] = {
      {TEXT("BICEPS"), TEXT("Biceps_Mass"), -0.3f, 1.4f},
      {TEXT("TRICEPS"), TEXT("Triceps_Mass"), -0.3f, 1.4f},
      {TEXT("FOREARMS"), TEXT("Forearms_Mass"), -0.3f, 1.4f},
      {TEXT("WAIST SLIM"), TEXT("Waist_Slim"), -0.4f, 1.3f},
      {TEXT("ABS DEF"), TEXT("Abs_Definition"), 0.0f, 1.4f},
      {TEXT("BELLY MASS"), TEXT("Belly_Mass"), -0.2f, 1.4f},
  };
  static const FMorphSliderDef LowerBodyMorphDefs[] = {
      {TEXT("HIPS WIDTH"), TEXT("Hips_Width"), -0.3f, 1.4f},
      {TEXT("GLUTES"), TEXT("Glutes_Mass"), -0.3f, 1.4f},
      {TEXT("THIGHS"), TEXT("Thighs_Mass"), -0.3f, 1.4f},
      {TEXT("CALVES"), TEXT("Calves_Mass"), -0.3f, 1.4f},
  };
  static const FMorphSliderDef FaceSculptMorphDefs[] = {
      {TEXT("FACE WIDTH"), TEXT("Face_Width"), 0.0f, 1.3f},
      {TEXT("FACE SLIM"), TEXT("Face_Slim"), 0.0f, 1.3f},
      {TEXT("JAW WIDTH"), TEXT("Jaw_Width"), -0.3f, 1.3f},
      {TEXT("JAW SQUARE"), TEXT("Jaw_Square"), 0.0f, 1.3f},
      {TEXT("CHIN LENGTH"), TEXT("Chin_Length"), -0.4f, 1.3f},
      {TEXT("CHIN PROJ"), TEXT("Chin_Prominence"), -0.4f, 1.3f},
      {TEXT("CHEEKBONES"), TEXT("Cheekbones_High"), 0.0f, 1.3f},
      {TEXT("CHEEKS FULL"), TEXT("Cheeks_Full"), 0.0f, 1.3f},
      {TEXT("CHEEK HOLLOW"), TEXT("Cheeks_Hollow"), 0.0f, 1.3f},
      {TEXT("BROW RIDGE"), TEXT("Brow_Ridge"), -0.3f, 1.3f},
      {TEXT("NOSE LENGTH"), TEXT("Nose_Length"), -0.4f, 1.3f},
      {TEXT("NOSE WIDTH"), TEXT("Nose_Width"), -0.4f, 1.3f},
      {TEXT("NOSE BRIDGE"), TEXT("Nose_Bridge"), -0.4f, 1.3f},
      {TEXT("LIPS FULL"), TEXT("Lips_Fullness"), -0.3f, 1.3f},
  };

  (void)BuildGrid;
  (void)BodyMorphKeys;
  (void)ArchetypeMorphDefs;
  (void)UpperBodyMorphDefs;
  (void)ArmsCoreMorphDefs;
  (void)LowerBodyMorphDefs;

  TSharedRef<SUniformGridPanel> CustomSkinGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  for (int32 i = 0; i < UE_ARRAY_COUNT(SkinPalette); ++i) {
    const FLinearColor Col = SkinPalette[i].Color;
    CustomSkinGrid->AddSlot(i % 7,
                            i / 7)[SNew(SBox).HeightOverride(22).ToolTipText(
        FText::FromString(SkinPalette[i].Name))[HQ::Selectable(
        SNew(SBorder).BorderImage(HQ::Box(Col, HQ::Clear(), 3.f, 0.f)),
        TAttribute<bool>::CreateLambda([this, Col] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.SkinTone.Equals(Col, 0.02f);
        }),
        FOnClicked::CreateLambda([this, Col] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.bCustomBodyUseOriginalMats = false;
            if (H->Progress->Hero.Costume.SuitStyle <= 0)
              H->Progress->Hero.Costume.SuitStyle = 1;
            H->Progress->Hero.Costume.SkinTone = Col;
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Clear(), HQ::Gold(), 4.f, 2.f),
        HQ::Box(HQ::Clear(), HQ::Sky(.25f), 4.f, 1.f),
        HQ::Box(HQ::Clear(), FLinearColor::White, 4.f, 1.5f), FMargin(2))]];
  }

  // Mutable Hero Base Selector (CoH Male, CoH Female, CoH Huge, Heroic UE5) + Welded HD Head Picker!
  struct FMutableBaseOpt {
    const TCHAR *Label;
    const TCHAR *AssetPath;
    const TCHAR *BodyKey;
    const TCHAR *DefHeadPat;
    const TCHAR *DefHeadGeo;
  };
  static const FMutableBaseOpt MutableBases[] = {
      {TEXT("COH MALE"),   TEXT("/Game/CoH/HeroCreator/CO_CoHMale"), TEXT("male"), TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01")},
      {TEXT("COH FEMALE"), TEXT("/Game/CoH/HeroCreator/CO_CoHFem"),  TEXT("fem"),  TEXT("HD_Fem_Face_Caucasian"),  TEXT("Head_Fem_Detailed_02")},
      {TEXT("COH HUGE"),   TEXT("/Game/CoH/HeroCreator/CO_CoHHuge"), TEXT("huge"), TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01")},
      {TEXT("HEROIC UE5"), TEXT("/Game/CoH/HeroCreator/CO_CoHHero"), TEXT(""),     TEXT(""),                       TEXT("")},
  };
  TSharedRef<SUniformGridPanel> MutableBaseGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < UE_ARRAY_COUNT(MutableBases); ++i) {
    const FString APath = MutableBases[i].AssetPath;
    const FString BKey  = MutableBases[i].BodyKey;
    const FString HPat  = MutableBases[i].DefHeadPat;
    const FString HGeo  = MutableBases[i].DefHeadGeo;
    MutableBaseGrid->AddSlot(i % 2, i / 2)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(MutableBases[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, APath] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress) return false;
          const FString Cur = H->Progress->Hero.Costume.MutableAsset.IsEmpty()
                                  ? TEXT("/Game/CoH/HeroCreator/CO_CoHMale")
                                  : H->Progress->Hero.Costume.MutableAsset;
          return Cur.Equals(APath, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, APath, BKey, HPat, HGeo] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            FCoHCostume &Cos = H->Progress->Hero.Costume;
            Cos.bEnabled = true;
            Cos.BaseModel = TEXT("Mutable");
            Cos.MutableAsset = APath;
            if (!BKey.IsEmpty()) Cos.CoHBody = BKey;
            Cos.MutableParams.RemoveAll([](const FCoHMutableParam &P) {
              return P.Name.Equals(TEXT("Head"), ESearchCase::IgnoreCase);
            });
            FLinearColor Matched;
            if (!HPat.IsEmpty() && UCoHGameRules::TryGetMatchedSkinToneForHead(HPat, HGeo, Matched)) {
              Cos.SkinTone = Matched;
            } else if (BKey.IsEmpty()) {
              Cos.SkinTone = FLinearColor(0.76f, 0.54f, 0.41f, 1.f);
            }
            H->RefreshBodyAndCostume();
            RebuildCostume();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  auto MakeMutableHeadBtn = [this](const FString &Label, const FString &OptName,
                                   const FString &SkinPat, const FString &SkinGeo) {
    return HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, OptName] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress) return false;
          for (const FCoHMutableParam &P : H->Progress->Hero.Costume.MutableParams) {
            if (P.Name.Equals(TEXT("Head"), ESearchCase::IgnoreCase))
              return P.Option.Equals(OptName, ESearchCase::IgnoreCase);
          }
          return OptName.Equals(TEXT("Caucasian"), ESearchCase::IgnoreCase) ||
                 OptName.Equals(TEXT("Classic"), ESearchCase::IgnoreCase) ||
                 OptName.Equals(TEXT("Heroic"), ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, OptName, SkinPat, SkinGeo] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            FCoHCostume &Cos = H->Progress->Hero.Costume;
            FCoHMutableParam *Found = Cos.MutableParams.FindByPredicate([](const FCoHMutableParam &P) {
              return P.Name.Equals(TEXT("Head"), ESearchCase::IgnoreCase);
            });
            if (Found) {
              Found->Kind = 0;
              Found->Option = OptName;
            } else {
              FCoHMutableParam N;
              N.Name = TEXT("Head");
              N.Kind = 0;
              N.Option = OptName;
              Cos.MutableParams.Add(N);
            }
            FLinearColor Matched;
            if (UCoHGameRules::TryGetMatchedSkinToneForHead(SkinPat, SkinGeo, Matched)) {
              Cos.SkinTone = Matched;
            }
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 6));
  };

  TSharedRef<SVerticalBox> MutableHeadBox = SNew(SVerticalBox);
  {
    const ACoHHeroCharacter *CurH = Hero();
    const FString CurMA = (CurH && CurH->Progress)
                              ? CurH->Progress->Hero.Costume.MutableAsset
                              : FString();
    TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
    if (CurMA.Contains(TEXT("CO_CoHFem"), ESearchCase::IgnoreCase)) {
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("CLASSIC"), TEXT("Classic"), TEXT("HD_Fem_Face_Caucasian"), TEXT("Head_Fem_Detailed_02"))];
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("DETAILED"), TEXT("Detailed"), TEXT("HD_Fem_Face_Fair"), TEXT("Head_Fem_Detailed_01"))];
    } else if (CurMA.Contains(TEXT("CO_CoHHuge"), ESearchCase::IgnoreCase)) {
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("HEROIC"), TEXT("Heroic"), TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01"))];
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("CLASSIC"), TEXT("Classic"), TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01"))];
    } else {
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("CAUCASIAN"), TEXT("Caucasian"), TEXT("HD_Male_Face_Caucasian"), TEXT("Head_Male_Detailed_01"))];
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("AFRICAN"), TEXT("African"), TEXT("HD_Male_Face_African"), TEXT("Head_Male_African"))];
      Row->AddSlot().FillWidth(1).Padding(2, 0)[MakeMutableHeadBtn(TEXT("ASIAN"), TEXT("Asian"), TEXT("HD_Male_Face_Asian"), TEXT("Head_Male_Asian"))];
    }
    MutableHeadBox->AddSlot().AutoHeight()[Row];
  }

  TSharedRef<SVerticalBox> ModernBodySection =
      SNew(SVerticalBox).Visibility_Lambda([IsModularActive] {
        return IsModularActive() ? EVisibility::Collapsed
                                 : EVisibility::Visible;
      }) +
      SVerticalBox::Slot().AutoHeight()
          [SNew(SVerticalBox).Visibility_Lambda([IsMutableActive] {
            return IsMutableActive() ? EVisibility::Visible
                                     : EVisibility::Collapsed;
          }) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 6)[HQ::Text(
               TEXT("MUTABLE HERO BASE"), HQ::Label(11), HQ::Gold())] +
           SVerticalBox::Slot().AutoHeight()[MutableBaseGrid] +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SVerticalBox).Visibility_Lambda([IsCoHMutableActive] {
                 return IsCoHMutableActive() ? EVisibility::Visible
                                             : EVisibility::Collapsed;
               }) +
                SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 6)[HQ::Text(
                    TEXT("WELDED HD HEAD"), HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight()[MutableHeadBox] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
                    TEXT("COH PROPORTION SLIDERS"), HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("HEIGHT"), [](const FCoHCostume &C) { return C.ScaleHeight; },
                    [](FCoHCostume &C, float V) { C.ScaleHeight = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("PHYSIQUE"), [](const FCoHCostume &C) { return C.ScalePhysique; },
                    [](FCoHCostume &C, float V) { C.ScalePhysique = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("HEAD"), [](const FCoHCostume &C) { return C.ScaleHead; },
                    [](FCoHCostume &C, float V) { C.ScaleHead = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("SHOULDERS"), [](const FCoHCostume &C) { return C.ScaleShoulders; },
                    [](FCoHCostume &C, float V) { C.ScaleShoulders = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("CHEST"), [](const FCoHCostume &C) { return C.ScaleChest; },
                    [](FCoHCostume &C, float V) { C.ScaleChest = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("WAIST"), [](const FCoHCostume &C) { return C.ScaleWaist; },
                    [](FCoHCostume &C, float V) { C.ScaleWaist = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("HIPS"), [](const FCoHCostume &C) { return C.ScaleHips; },
                    [](FCoHCostume &C, float V) { C.ScaleHips = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("LEGS"), [](const FCoHCostume &C) { return C.ScaleLegs; },
                    [](FCoHCostume &C, float V) { C.ScaleLegs = V; })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeDirectSlider(
                    TEXT("ARMS"), [](const FCoHCostume &C) { return C.ScaleArms; },
                    [](FCoHCostume &C, float V) { C.ScaleArms = V; })]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 6)[HQ::Text(
               TEXT("SKIN TONE"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[CustomSkinGrid]] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 3)
          [SNew(SBox).Visibility_Lambda([IsCoHMutableActive] {
            return IsCoHMutableActive() ? EVisibility::Collapsed
                                        : EVisibility::Visible;
          })[MakeModernSlider(
              TEXT("HEIGHT"), 0.80f, 1.35f, 1.f,
              [](const FCoHCostume &C) {
                return C.BodyScale > 0.f ? C.BodyScale : 1.f;
              },
              [](FCoHCostume &C, float V) { C.BodyScale = V; })]] +
      SVerticalBox::Slot().AutoHeight()
          [SNew(SVerticalBox).Visibility_Lambda([IsCustomBodyActive] {
            return IsCustomBodyActive() ? EVisibility::Visible
                                        : EVisibility::Collapsed;
          }) +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 14, 0,
               6)[SNew(SHorizontalBox) +
                  SHorizontalBox::Slot().FillWidth(1).VAlign(
                      VAlign_Center)[HQ::Text(TEXT("CUSTOM BODY LIBRARY"),
                                              HQ::Label(11), HQ::Gold())] +
                  SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                      TEXT("REFRESH"), HQ::EBtn::Secondary,
                      FOnClicked::CreateLambda([this] {
                        bCostumeCatalogLoaded = false;
                        CachedCustomBodies.Reset();
                        CachedGearIds.Reset();
                        RebuildCostume();
                        return FReply::Handled();
                      }),
                      true, 8.f, 24.f)]] +
           SVerticalBox::Slot()
               .AutoHeight()[SAssignNew(CustomBodiesBox, SVerticalBox)] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 6)[HQ::Text(
               TEXT("BODY SURFACE MODE"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SHorizontalBox) +
                SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3,
                                                            0)[HQ::Selectable(
                    SNew(STextBlock)
                        .Text(FText::FromString(TEXT("ORIGINAL TEXTURES")))
                        .Font(HQ::Label(10))
                        .Justification(ETextJustify::Center),
                    TAttribute<bool>::CreateLambda([this] {
                      const ACoHHeroCharacter *H = Hero();
                      return !H || !H->Progress ||
                             H->Progress->Hero.Costume
                                 .bCustomBodyUseOriginalMats;
                    }),
                    FOnClicked::CreateLambda([this] {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.bCustomBodyUseOriginalMats =
                            true;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                      return FReply::Handled();
                    }),
                    HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
                    HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
                    HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f),
                    FMargin(6, 7))] +
                SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 0,
                                                            0)[HQ::Selectable(
                    SNew(STextBlock)
                        .Text(FText::FromString(TEXT("HERO SUIT SHADER")))
                        .Font(HQ::Label(10))
                        .Justification(ETextJustify::Center),
                    TAttribute<bool>::CreateLambda([this] {
                      const ACoHHeroCharacter *H = Hero();
                      return H && H->Progress &&
                             !H->Progress->Hero.Costume
                                  .bCustomBodyUseOriginalMats;
                    }),
                    FOnClicked::CreateLambda([this] {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.bCustomBodyUseOriginalMats =
                            false;
                        if (H->Progress->Hero.Costume.SuitStyle <= 0)
                          H->Progress->Hero.Costume.SuitStyle = 1;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                      return FReply::Handled();
                    }),
                    HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
                    HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
                    HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f),
                    FMargin(6, 7))]] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 12, 0, 6)[HQ::Text(TEXT("SKIN TONE (HEAD & BARE ARMS)"),
                                     HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[CustomSkinGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 10, 0, 0)[SNew(STextBlock)
                                .Font(HQ::Body(11))
                                .ColorAndOpacity(FSlateColor(HQ::Dim()))
                                .AutoWrapText(true)
                                .Text(FText::FromString(TEXT(
                                    "Drop Tripo3D or TRELLIS bodies into "
                                    "Tools/custom_bodies/ and run "
                                    "Tools/ingest_custom_bodies.ps1 to add new "
                                    "animated hero bodies automatically.")))]] +
      SVerticalBox::Slot().AutoHeight()
          [SNew(SVerticalBox).Visibility_Lambda([IsMetaHumanActive] {
            return IsMetaHumanActive() ? EVisibility::Visible
                                       : EVisibility::Collapsed;
          }) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0, 6)[HQ::Text(
               TEXT("METAHUMAN CHARACTER PRESETS"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot()
               .AutoHeight()[SAssignNew(CostumeFacePresetsBox, SVerticalBox)]];

  // 1-Click Quick-Start Hero Templates + Randomizer (applies clean curated suit, pants, fabric & colors)
  struct FQuickHeroPreset {
    const TCHAR *Label;
    int32 Style;
    int32 Finish;
    const TCHAR *PantsId;
    bool bBareArms;
    bool bSuitBoots;
    bool bSuitGloves;
    FLinearColor Pri;
    FLinearColor Sec;
    FLinearColor Acc;
  };
  static const FQuickHeroPreset QuickPresets[] = {
      {TEXT("PARAGON"), 1, 1, TEXT("Tights"), false, true, true,
       FLinearColor(0.08f, 0.24f, 0.72f, 1.f),
       FLinearColor(0.78f, 0.12f, 0.14f, 1.f),
       FLinearColor(0.95f, 0.78f, 0.20f, 1.f)},
      {TEXT("CYBER"), 6, 5, TEXT("Pants_Pants_Tight"), false, true, true,
       FLinearColor(0.14f, 0.18f, 0.24f, 1.f),
       FLinearColor(0.28f, 0.34f, 0.42f, 1.f),
       FLinearColor(0.12f, 0.85f, 1.0f, 1.f)},
      {TEXT("BRAWLER"), 4, 4, TEXT("Jeans"), true, false, false,
       FLinearColor(0.18f, 0.18f, 0.20f, 1.f),
       FLinearColor(0.14f, 0.24f, 0.42f, 1.f),
       FLinearColor(0.82f, 0.54f, 0.18f, 1.f)},
      {TEXT("TACTICAL"), 3, 2, TEXT("Pants_Loose"), false, true, true,
       FLinearColor(0.12f, 0.16f, 0.14f, 1.f),
       FLinearColor(0.10f, 0.11f, 0.13f, 1.f),
       FLinearColor(0.86f, 0.68f, 0.22f, 1.f)},
      {TEXT("MYSTIC"), 2, 3, TEXT("Pants_Pants_Loose"), false, true, false,
       FLinearColor(0.46f, 0.08f, 0.18f, 1.f),
       FLinearColor(0.10f, 0.08f, 0.16f, 1.f),
       FLinearColor(0.96f, 0.78f, 0.24f, 1.f)},
  };
  TSharedRef<SUniformGridPanel> QuickPresetGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 qi = 0; qi < UE_ARRAY_COUNT(QuickPresets); ++qi) {
    QuickPresetGrid->AddSlot(qi % 3, qi / 3)[HQ::Button(
        QuickPresets[qi].Label, HQ::EBtn::Secondary,
        FOnClicked::CreateLambda([this, qi] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            FCoHCostume &Cos = H->Progress->Hero.Costume;
            const FQuickHeroPreset &P = QuickPresets[qi];
            Cos.bEnabled = true;
            Cos.bCustomBodyUseOriginalMats = false;
            Cos.SuitStyle = P.Style;
            Cos.SuitFinish = P.Finish;
            Cos.MutablePantsGeoId = P.PantsId;
            Cos.bBareArms = P.bBareArms;
            Cos.bSuitBoots = P.bSuitBoots;
            Cos.bSuitGloves = P.bSuitGloves;
            Cos.PrimaryColor = P.Pri;
            Cos.SecondaryColor = P.Sec;
            Cos.AccentColor = P.Acc;
            for (FCoHClassicPart &CP : Cos.ClassicParts) {
              CP.Color1 = CP.Slot.Equals(TEXT("Pants"), ESearchCase::IgnoreCase)
                              ? P.Sec
                              : P.Pri;
              CP.Color2 = P.Acc;
            }
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
            if (F.IsValid()) F->SaveStageCostume();
          }
          return FReply::Handled();
        }),
        true, 9.f, 26.f)];
  }
  QuickPresetGrid->AddSlot(5 % 3, 5 / 3)[HQ::Button(
      TEXT("RANDOMIZE"), HQ::EBtn::Primary,
      FOnClicked::CreateLambda([this] {
        if (ACoHHeroCharacter *H = Hero();
            H && H->Progress && H->Progress->bHasRecord) {
          static const FLinearColor RandColors[] = {
              FLinearColor(0.08f, 0.26f, 0.78f, 1.f),
              FLinearColor(0.80f, 0.12f, 0.14f, 1.f),
              FLinearColor(0.12f, 0.56f, 0.28f, 1.f),
              FLinearColor(0.52f, 0.14f, 0.68f, 1.f),
              FLinearColor(0.14f, 0.16f, 0.20f, 1.f),
              FLinearColor(0.88f, 0.52f, 0.10f, 1.f),
              FLinearColor(0.10f, 0.64f, 0.72f, 1.f),
              FLinearColor(0.94f, 0.80f, 0.22f, 1.f),
              FLinearColor(0.88f, 0.90f, 0.94f, 1.f),
          };
          static const TCHAR *RandPants[] = {
              TEXT("Tights"), TEXT("Pants_Pants_Tight"), TEXT("Pants_Pants_Loose"),
              TEXT("Pants_Loose"), TEXT("Jeans"), TEXT("Pants_Pants_Baggy")};
          FCoHCostume &Cos = H->Progress->Hero.Costume;
          Cos.bEnabled = true;
          Cos.bCustomBodyUseOriginalMats = false;
          Cos.SuitStyle = FMath::RandRange(1, 6);
          Cos.SuitFinish = FMath::RandRange(0, 5);
          Cos.MutablePantsGeoId = RandPants[FMath::RandRange(0, UE_ARRAY_COUNT(RandPants) - 1)];
          Cos.bBareArms = FMath::RandBool();
          Cos.PrimaryColor = RandColors[FMath::RandRange(0, UE_ARRAY_COUNT(RandColors) - 1)];
          Cos.SecondaryColor = RandColors[FMath::RandRange(0, UE_ARRAY_COUNT(RandColors) - 1)];
          Cos.AccentColor = RandColors[FMath::RandRange(0, UE_ARRAY_COUNT(RandColors) - 1)];
          for (FCoHClassicPart &CP : Cos.ClassicParts) {
            CP.Color1 = CP.Slot.Equals(TEXT("Pants"), ESearchCase::IgnoreCase)
                            ? Cos.SecondaryColor
                            : Cos.PrimaryColor;
            CP.Color2 = Cos.AccentColor;
          }
          H->ApplyCostumeAppearance();
          bCostumeChanged = true;
          if (F.IsValid()) F->SaveStageCostume();
        }
        return FReply::Handled();
      }),
      true, 9.f, 26.f)];

  TSharedRef<SWidget> BodyPage =
      SNew(SScrollBox) +
      SScrollBox::Slot()
          [SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)[HQ::Text(
               TEXT("QUICK START TEMPLATES"), HQ::Label(11), HQ::Gold())] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[QuickPresetGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[HQ::Text(
               TEXT("BASE MODEL"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[ModelGrid] +
           SVerticalBox::Slot().AutoHeight()[ClassicBodyBox.ToSharedRef()] +
           SVerticalBox::Slot().AutoHeight()[ModernBodySection]];

  // ---- Sub-Tab 1: FACE & HAIR ----
  TSharedRef<SUniformGridPanel> HairGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < UE_ARRAY_COUNT(HairOptions); ++i) {
    const FString AssetId = HairOptions[i].Asset;
    HairGrid->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(HairOptions[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, AssetId] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.HairAsset == AssetId;
        }),
        FOnClicked::CreateLambda([this, AssetId] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord)
            return FReply::Handled();
          H->Progress->Hero.Costume.bEnabled = true;
          H->Progress->Hero.Costume.HairAsset = AssetId;
          H->ApplyCostumeAppearance();
          bCostumeChanged = true;
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  TSharedRef<SUniformGridPanel> BeardGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < UE_ARRAY_COUNT(BeardOptions); ++i) {
    const FString AssetId = BeardOptions[i].Asset;
    BeardGrid->AddSlot(i % 2, i / 2)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(BeardOptions[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, AssetId] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.BeardAsset == AssetId;
        }),
        FOnClicked::CreateLambda([this, AssetId] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord)
            return FReply::Handled();
          H->Progress->Hero.Costume.bEnabled = true;
          H->Progress->Hero.Costume.BeardAsset = AssetId;
          H->ApplyCostumeAppearance();
          bCostumeChanged = true;
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  TSharedRef<SUniformGridPanel> SkinGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  for (int32 i = 0; i < UE_ARRAY_COUNT(SkinPalette); ++i) {
    const FLinearColor Col = SkinPalette[i].Color;
    SkinGrid->AddSlot(i % 7, i / 7)[SNew(SBox).HeightOverride(24).ToolTipText(
        FText::FromString(SkinPalette[i].Name))[HQ::Selectable(
        SNew(SBorder).BorderImage(HQ::Box(Col, HQ::Clear(), 3.f, 0.f)),
        TAttribute<bool>::CreateLambda([this, Col] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.SkinTone.Equals(Col, 0.02f);
        }),
        FOnClicked::CreateLambda([this, Col] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.SkinTone = Col;
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Clear(), HQ::Gold(), 4.f, 2.f),
        HQ::Box(HQ::Clear(), HQ::Sky(.25f), 4.f, 1.f),
        HQ::Box(HQ::Clear(), FLinearColor::White, 4.f, 1.5f), FMargin(2))]];
  }

  auto MakeHairSlider =
      [this](
          const TCHAR *Label, float MinV, float MaxV, float DefaultV,
          const TCHAR *Unit, TFunction<float(const FCoHCostume &)> GetFn,
          TFunction<void(FCoHCostume &, float)> SetFn) -> TSharedRef<SWidget> {
    const FString UnitStr(Unit);
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 8, 0)[SNew(SBox).WidthOverride(
                   98)[HQ::Text(Label, HQ::Label(10), HQ::Ink())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(MinV)
                    .MaxValue(MaxV)
                    .Value_Lambda([this, MinV, MaxV, DefaultV, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      return (H && H->Progress)
                                 ? FMath::Clamp(
                                       GetFn(H->Progress->Hero.Costume), MinV,
                                       MaxV)
                                 : DefaultV;
                    })
                    .OnValueChanged_Lambda(
                        [this, MinV, MaxV, SetFn](float Val) {
                          if (ACoHHeroCharacter *H = Hero();
                              H && H->Progress && H->Progress->bHasRecord) {
                            SetFn(H->Progress->Hero.Costume,
                                  FMath::Clamp(Val, MinV, MaxV));
                            H->Progress->Hero.Costume.bEnabled = true;
                            H->ApplyCostumeAppearance();
                            bCostumeChanged = true;
                          }
                        })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   46)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Sky()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, MinV, MaxV, DefaultV, UnitStr,
                                         GetFn] {
                             const ACoHHeroCharacter *H = Hero();
                             const float V =
                                 (H && H->Progress)
                                     ? FMath::Clamp(
                                           GetFn(H->Progress->Hero.Costume),
                                           MinV, MaxV)
                                     : DefaultV;
                             return FText::FromString(
                                 MinV < 0.f ? FString::Printf(TEXT("%+.1f%s"),
                                                              V, *UnitStr)
                                            : FString::Printf(TEXT("%.2f%s"), V,
                                                              *UnitStr));
                           })]];
  };

  TSharedRef<SWidget> FaceHairPage =
      SNew(SScrollBox) +
      SScrollBox::Slot()
          [SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[HQ::Text(
               TEXT("METAHUMAN FACE GALLERY"), HQ::Label(11), HQ::Gold())] +
           SVerticalBox::Slot()
               .AutoHeight()[SAssignNew(FaceTabPresetsBox, SVerticalBox)] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
               TEXT("SKIN TONE & ETHNICITY"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[SkinGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 12, 0,
               4)[SNew(SHorizontalBox) +
                  SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                      [HQ::Text(TEXT("EYE COLOR"), HQ::Label(11), HQ::Sky())] +
                  SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                      TEXT("GLOWING EYES"), HQ::EBtn::Secondary,
                      FOnClicked::CreateLambda([this] {
                        if (ACoHHeroCharacter *H = Hero();
                            H && H->Progress && H->Progress->bHasRecord) {
                          FCoHCostume &Cos = H->Progress->Hero.Costume;
                          Cos.bEnabled = true;
                          Cos.EyeGlow = Cos.EyeGlow > 0.5f ? 0.f : 4.5f;
                          H->ApplyCostumeAppearance();
                          bCostumeChanged = true;
                        }
                        return FReply::Handled();
                      }),
                      true, 10.f, 26.f)]] +
           SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
               GearPalette,
               [this](const FLinearColor &C) {
                 const ACoHHeroCharacter *H = Hero();
                 return H && H->Progress &&
                        H->Progress->Hero.Costume.EyeColor.Equals(C, 0.02f);
               },
               [this](const FLinearColor &C) {
                 if (ACoHHeroCharacter *H = Hero();
                     H && H->Progress && H->Progress->bHasRecord) {
                   H->Progress->Hero.Costume.bEnabled = true;
                   H->Progress->Hero.Costume.EyeColor = C;
                   H->ApplyCostumeAppearance();
                   bCostumeChanged = true;
                 }
               })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
               TEXT("HAIRSTYLE (METAHUMAN)"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[HairGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 10, 0,
               4)[SNew(SHorizontalBox) +
                  SHorizontalBox::Slot().FillWidth(1).VAlign(
                      VAlign_Center)[HQ::Text(TEXT("HAIR POSITION & SCALE"),
                                              HQ::Label(11), HQ::Sky())] +
                  SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                      TEXT("RESET HAIR"), HQ::EBtn::Secondary,
                      FOnClicked::CreateLambda([this] {
                        if (ACoHHeroCharacter *H = Hero();
                            H && H->Progress && H->Progress->bHasRecord) {
                          H->Progress->Hero.Costume.HairOffset =
                              FVector::ZeroVector;
                          H->Progress->Hero.Costume.HairScale = 1.f;
                          H->ApplyCostumeAppearance();
                          bCostumeChanged = true;
                        }
                        return FReply::Handled();
                      }),
                      true, 8.f, 24.f)]] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeHairSlider(
               TEXT("HAIR UP/DOWN"), -25.f, 25.f, 0.f, TEXT("cm"),
               [](const FCoHCostume &C) { return (float)C.HairOffset.Z; },
               [](FCoHCostume &C, float V) { C.HairOffset.Z = V; })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeHairSlider(
               TEXT("HAIR FWD/BACK"), -20.f, 20.f, 0.f, TEXT("cm"),
               [](const FCoHCostume &C) { return (float)C.HairOffset.Y; },
               [](FCoHCostume &C, float V) { C.HairOffset.Y = V; })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeHairSlider(
               TEXT("HAIR L / R"), -15.f, 15.f, 0.f, TEXT("cm"),
               [](const FCoHCostume &C) { return (float)C.HairOffset.X; },
               [](FCoHCostume &C, float V) { C.HairOffset.X = V; })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 2)[MakeHairSlider(
               TEXT("HAIR SCALE"), 0.6f, 1.5f, 1.f, TEXT("x"),
               [](const FCoHCostume &C) {
                 return C.HairScale > 0.f ? C.HairScale : 1.f;
               },
               [](FCoHCostume &C, float V) { C.HairScale = V; })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
               TEXT("FACIAL HAIR"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[BeardGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
               TEXT("HAIR COLOR"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
               HairPalette,
               [this](const FLinearColor &C) {
                 const ACoHHeroCharacter *H = Hero();
                 return H && H->Progress &&
                        H->Progress->Hero.Costume.HairColor.Equals(C, 0.02f);
               },
               [this](const FLinearColor &C) {
                 if (ACoHHeroCharacter *H = Hero();
                     H && H->Progress && H->Progress->bHasRecord) {
                   H->Progress->Hero.Costume.bEnabled = true;
                   H->Progress->Hero.Costume.HairColor = C;
                   H->ApplyCostumeAppearance();
                   bCostumeChanged = true;
                 }
               })] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 14,
               0, 0)[SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                         [HQ::Text(TEXT("FACE SCULPT MORPHS (14 LIVE TARGETS)"),
                                   HQ::Label(11), HQ::Gold())] +
                     SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                         TEXT("RESET FACE"), HQ::EBtn::Secondary,
                         FOnClicked::CreateLambda([this] {
                           if (ACoHHeroCharacter *H = Hero();
                               H && H->Progress && H->Progress->bHasRecord) {
                             FCoHCostume &Cos = H->Progress->Hero.Costume;
                             for (const TCHAR *K : FaceMorphKeys)
                               Cos.RemoveMorphWeight(K);
                             H->ApplyCostumeAppearance();
                             bCostumeChanged = true;
                           }
                           return FReply::Handled();
                         }),
                         true, 8.f, 24.f)]] +
           SVerticalBox::Slot().AutoHeight()[MakeMorphGroupBox(
               TEXT("FACIAL STRUCTURE"), FaceSculptMorphDefs)]];

  // ---- Sub-Tab 2: SUIT STYLE ----
  static const TCHAR *PatternLabels[] = {
      TEXT("ORIGINAL"),        TEXT("CLASSIC SUIT"),    TEXT("V-CHEVRON"),
      TEXT("TECH ARMOR"),      TEXT("BRAWLER"),         TEXT("SPLIT TONE"),
      TEXT("CYBER PLATE"),     TEXT("LEOTARD"),         TEXT("LEO + TIGHTS"),
      TEXT("HALTER LEO"),      TEXT("CROP + TIGHTS")};
  TSharedRef<SUniformGridPanel> PatternGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < 11; ++i) {
    PatternGrid->AddSlot(i % 2, i / 2)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(PatternLabels[i]))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, i] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress && H->Progress->Hero.Costume.SuitStyle == i;
        }),
        FOnClicked::CreateLambda([this, i] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.SuitStyle = i;
            H->Progress->Hero.Costume.bCustomBodyUseOriginalMats = (i == 0);
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  static const TCHAR *FinishLabels[] = {TEXT("SPANDEX"), TEXT("HEX TECH"),
                                        TEXT("KEVLAR"),  TEXT("SATIN/LATEX"),
                                        TEXT("RIBBED"),  TEXT("METALLIC")};
  TSharedRef<SUniformGridPanel> FinishRow =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < 6; ++i) {
    FinishRow->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(FinishLabels[i]))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, i] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress && H->Progress->Hero.Costume.SuitFinish == i;
        }),
        FOnClicked::CreateLambda([this, i] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.SuitFinish = i;
            H->Progress->Hero.Costume.bCustomBodyUseOriginalMats = false;
            if (H->Progress->Hero.Costume.SuitStyle <= 0)
              H->Progress->Hero.Costume.SuitStyle = 1;
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Sky(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  static const TCHAR *CollarMaskLabels[] = {
      TEXT("OPEN NECK"), TEXT("TURTLENECK"), TEXT("DOMINO MASK"),
      TEXT("HALF COWL"), TEXT("FULL MASK")};
  TSharedRef<SUniformGridPanel> CollarMaskGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < 5; ++i) {
    CollarMaskGrid->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(CollarMaskLabels[i]))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, i] {
          const ACoHHeroCharacter *H = Hero();
          return H && H->Progress &&
                 H->Progress->Hero.Costume.CollarMaskMode == i;
        }),
        FOnClicked::CreateLambda([this, i] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.CollarMaskMode = i;
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(5, 6))];
  }

  // ---- Sub-Tab 2: SUIT STYLE / ORIGINAL COH PARTS ----
  struct FClassicSlotBtn {
    const TCHAR *Id;
    const TCHAR *Label;
  };
  static const FClassicSlotBtn ClassicSlots[] = {
      {TEXT("Head"), TEXT("HEAD")},
      {TEXT("Hair"), TEXT("HAIR")},
      {TEXT("EyeDetail"), TEXT("EYES")},
      {TEXT("Chest"), TEXT("CHEST")},
      {TEXT("ChestDetail"), TEXT("EMBLEM")},
      {TEXT("Shoulders"), TEXT("SHOULDERS")},
      {TEXT("Gloves"), TEXT("GLOVES")},
      {TEXT("Belt"), TEXT("BELT")},
      {TEXT("Pants"), TEXT("PANTS")},
      {TEXT("Boots"), TEXT("BOOTS")},
      {TEXT("Cape"), TEXT("CAPE")},
      {TEXT("Collar"), TEXT("COLLAR")},
  };
  TSharedRef<SUniformGridPanel> ClassicSlotGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  for (int32 i = 0; i < UE_ARRAY_COUNT(ClassicSlots); ++i) {
    const FString Sid = ClassicSlots[i].Id;
    ClassicSlotGrid->AddSlot(i % 4, i / 4)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(ClassicSlots[i].Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, Sid] {
              return FSlateColor(ActiveClassicSlot == Sid ? FLinearColor::White
                                                          : HQ::Muted());
            }),
        TAttribute<bool>::CreateLambda(
            [this, Sid] { return ActiveClassicSlot == Sid; }),
        FOnClicked::CreateLambda([this, Sid] {
          ActiveClassicSlot = Sid;
          RebuildCostume();
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  auto PickClassicColor = [this](const FLinearColor &Col, int32 Channel) {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return;
    FCoHCostume &Cos = H->Progress->Hero.Costume;
    for (FCoHClassicPart &P : Cos.ClassicParts) {
      if (P.Slot.Equals(ActiveClassicSlot, ESearchCase::IgnoreCase)) {
        if (Channel == 2)
          P.Color2 = Col;
        else
          P.Color1 = Col;
      }
    }
    H->ApplyCostumeAppearance();
    bCostumeChanged = true;
  };

  auto BuildClassicPalette =
      [this, RulesPtr, PickClassicColor](int32 Channel) -> TSharedRef<SWidget> {
    TSharedRef<SUniformGridPanel> Grid =
        SNew(SUniformGridPanel).SlotPadding(FMargin(1));
    if (!RulesPtr)
      return Grid;
    const TArray<FLinearColor> &BPal = RulesPtr->ClassicCatalog().BodyPalette;
    const int32 MaxB = FMath::Min(BPal.Num(), 90);
    for (int32 i = 0; i < MaxB; ++i) {
      const FLinearColor Col = BPal[i];
      Grid->AddSlot(i % 10,
                    i / 10)[SNew(SBox).HeightOverride(16)[HQ::Selectable(
          SNew(SBorder).BorderImage(HQ::Box(Col, HQ::Clear(), 2.f, 0.f)),
          TAttribute<bool>::CreateLambda([this, Col, Channel] {
            const ACoHHeroCharacter *H = Hero();
            if (!H || !H->Progress)
              return false;
            for (const FCoHClassicPart &P :
                 H->Progress->Hero.Costume.ClassicParts) {
              if (P.Slot.Equals(ActiveClassicSlot, ESearchCase::IgnoreCase))
                return (Channel == 2 ? P.Color2 : P.Color1).Equals(Col, 0.02f);
            }
            return false;
          }),
          FOnClicked::CreateLambda([PickClassicColor, Col, Channel] {
            PickClassicColor(Col, Channel);
            return FReply::Handled();
          }),
          HQ::Box(HQ::Clear(), HQ::Gold(), 2.f, 2.f),
          HQ::Box(HQ::Clear(), HQ::Sky(.15f), 2.f, 0.5f),
          HQ::Box(HQ::Clear(), FLinearColor::White, 2.f, 1.f), FMargin(1))]];
    }
    return Grid;
  };

  auto MakeClassicFitSlider =
      [this](const TCHAR *Label, float MinV, float MaxV, float DefaultV,
             const TCHAR *UnitFmt,
             TFunction<float(const FCoHClassicPart &)> GetFn,
             TFunction<void(FCoHClassicPart &, float)> SetFn)
      -> TSharedRef<SWidget> {
    const FString Fmt(UnitFmt);
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 6, 0)[SNew(SBox).WidthOverride(
                   78)[HQ::Text(Label, HQ::Label(10), HQ::Ink())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(MinV)
                    .MaxValue(MaxV)
                    .Value_Lambda([this, MinV, MaxV, DefaultV, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      if (H && H->Progress) {
                        for (const FCoHClassicPart &P :
                             H->Progress->Hero.Costume.ClassicParts) {
                          if (P.Slot.Equals(ActiveClassicSlot,
                                            ESearchCase::IgnoreCase))
                            return FMath::Clamp(GetFn(P), MinV, MaxV);
                        }
                      }
                      return DefaultV;
                    })
                    .OnValueChanged_Lambda(
                        [this, MinV, MaxV, SetFn](float Val) {
                          ACoHHeroCharacter *H = Hero();
                          if (!H || !H->Progress || !H->Progress->bHasRecord)
                            return;
                          bool bFound = false;
                          for (FCoHClassicPart &P :
                               H->Progress->Hero.Costume.ClassicParts) {
                            if (P.Slot.Equals(ActiveClassicSlot,
                                              ESearchCase::IgnoreCase)) {
                              SetFn(P, FMath::Clamp(Val, MinV, MaxV));
                              bFound = true;
                            }
                          }
                          if (bFound) {
                            H->ApplyCostumeAppearance();
                            bCostumeChanged = true;
                          }
                        })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   48)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Sky()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda([this, MinV, MaxV, DefaultV, Fmt,
                                         GetFn] {
                             float V = DefaultV;
                             const ACoHHeroCharacter *H = Hero();
                             if (H && H->Progress) {
                               for (const FCoHClassicPart &P :
                                    H->Progress->Hero.Costume.ClassicParts) {
                                 if (P.Slot.Equals(ActiveClassicSlot,
                                                   ESearchCase::IgnoreCase)) {
                                   V = FMath::Clamp(GetFn(P), MinV, MaxV);
                                   break;
                                 }
                               }
                             }
                             if (Fmt == TEXT("x"))
                               return FText::FromString(
                                   FString::Printf(TEXT("%.2fx"), V));
                             if (Fmt == TEXT("deg"))
                               return FText::FromString(
                                   FString::Printf(TEXT("%+.0f deg"), V));
                             return FText::FromString(
                                 FString::Printf(TEXT("%+.1f"), V));
                           })]];
  };

  TSharedRef<SWidget> ClassicFitPanel =
      SNew(SBorder)
          .BorderImage(HQ::Box(HQ::C(0x071122, .68f), HQ::Sky(.22f), 5.f, 1.f))
          .Padding(FMargin(8, 6))
              [SNew(SVerticalBox) +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 0, 0,
                   4)[SNew(SHorizontalBox) +
                      SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                          [SNew(STextBlock)
                               .Font(HQ::Label(10))
                               .ColorAndOpacity(FSlateColor(HQ::Sky()))
                               .Text_Lambda([this] {
                                 return FText::FromString(FString::Printf(
                                     TEXT("ADJUST FIT: %s"),
                                     *ActiveClassicSlot.ToUpper()));
                               })] +
                      SHorizontalBox::Slot().AutoWidth().VAlign(
                          VAlign_Center)[HQ::Button(
                          TEXT("RESET FIT"), HQ::EBtn::Secondary,
                          FOnClicked::CreateLambda([this] {
                            ACoHHeroCharacter *H = Hero();
                            if (!H || !H->Progress || !H->Progress->bHasRecord)
                              return FReply::Handled();
                            for (FCoHClassicPart &P :
                                 H->Progress->Hero.Costume.ClassicParts) {
                              if (P.Slot.Equals(ActiveClassicSlot,
                                                ESearchCase::IgnoreCase)) {
                                P.Offset = FVector::ZeroVector;
                                P.Rotation = FRotator::ZeroRotator;
                                P.Scale = 1.f;
                                P.Scale3D = FVector::OneVector;
                              }
                            }
                            H->ApplyCostumeAppearance();
                            bCostumeChanged = true;
                            return FReply::Handled();
                          }),
                          true, 9.f, 22.f)]] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("UP / DOWN"), -15.f, 15.f, 0.f, TEXT("cm"),
                   [](const FCoHClassicPart &P) { return P.Offset.Z; },
                   [](FCoHClassicPart &P, float V) { P.Offset.Z = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("FWD / BACK"), -15.f, 15.f, 0.f, TEXT("cm"),
                   [](const FCoHClassicPart &P) { return P.Offset.Y; },
                   [](FCoHClassicPart &P, float V) { P.Offset.Y = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("LEFT / RIGHT"), -12.f, 12.f, 0.f, TEXT("cm"),
                   [](const FCoHClassicPart &P) { return P.Offset.X; },
                   [](FCoHClassicPart &P, float V) { P.Offset.X = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("SCALE"), 0.65f, 1.50f, 1.f, TEXT("x"),
                   [](const FCoHClassicPart &P) {
                     return P.Scale > 0.01f ? P.Scale : 1.f;
                   },
                   [](FCoHClassicPart &P, float V) { P.Scale = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("WIDTH (X)"), 0.55f, 1.65f, 1.f, TEXT("x"),
                   [](const FCoHClassicPart &P) {
                     return P.Scale3D.X > 0.01f ? P.Scale3D.X : 1.f;
                   },
                   [](FCoHClassicPart &P, float V) {
                     if (P.Scale3D.X <= 0.01f)
                       P.Scale3D = FVector::OneVector;
                     P.Scale3D.X = V;
                   })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("DEPTH (Y)"), 0.55f, 1.65f, 1.f, TEXT("x"),
                   [](const FCoHClassicPart &P) {
                     return P.Scale3D.Y > 0.01f ? P.Scale3D.Y : 1.f;
                   },
                   [](FCoHClassicPart &P, float V) {
                     if (P.Scale3D.Y <= 0.01f)
                       P.Scale3D = FVector::OneVector;
                     P.Scale3D.Y = V;
                   })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("HEIGHT (Z)"), 0.55f, 1.65f, 1.f, TEXT("x"),
                   [](const FCoHClassicPart &P) {
                     return P.Scale3D.Z > 0.01f ? P.Scale3D.Z : 1.f;
                   },
                   [](FCoHClassicPart &P, float V) {
                     if (P.Scale3D.Z <= 0.01f)
                       P.Scale3D = FVector::OneVector;
                     P.Scale3D.Z = V;
                   })] +
               SVerticalBox::Slot().AutoHeight().Padding(
                   0, 2)[MakeClassicFitSlider(
                   TEXT("TILT"), -30.f, 30.f, 0.f, TEXT("deg"),
                   [](const FCoHClassicPart &P) { return P.Rotation.Pitch; },
                   [](FCoHClassicPart &P, float V) { P.Rotation.Pitch = V; })]];

  SAssignNew(ClassicPartsBox, SVerticalBox)
          .Visibility_Lambda([IsModularActive] {
            return IsModularActive() ? EVisibility::Visible
                                     : EVisibility::Collapsed;
          }) +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 0, 0,
          6)[HQ::Text(TEXT("COSTUME SLOT"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight()[ClassicSlotGrid] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 10, 0, 4)[HQ::Text(TEXT("GEOMETRY"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot()
          .AutoHeight()[SAssignNew(ClassicGeosBox, SVerticalBox)] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 10, 0,
          4)[HQ::Text(TEXT("PATTERN / DETAIL"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot()
          .AutoHeight()[SAssignNew(ClassicPatternsBox, SVerticalBox)] +
      SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)[ClassicFitPanel] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 10, 0,
          4)[HQ::Text(TEXT("COLOR 1 (PRIMARY)"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight()[BuildClassicPalette(1)] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 10, 0,
          4)[HQ::Text(TEXT("COLOR 2 (SECONDARY)"), HQ::Label(11), HQ::Sky())] +
      SVerticalBox::Slot().AutoHeight()[BuildClassicPalette(2)] +
      SVerticalBox::Slot().AutoHeight().Padding(
          0, 10, 0,
          0)[HQ::Button(TEXT("APPLY SLOT COLORS TO ALL PARTS"),
                        HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                          ACoHHeroCharacter *H = Hero();
                          if (!H || !H->Progress || !H->Progress->bHasRecord)
                            return FReply::Handled();
                          FLinearColor C1(0.15f, 0.35f, 0.85f, 1.f),
                              C2(0.90f, 0.80f, 0.25f, 1.f);
                          for (const FCoHClassicPart &P :
                               H->Progress->Hero.Costume.ClassicParts) {
                            if (P.Slot.Equals(ActiveClassicSlot,
                                              ESearchCase::IgnoreCase)) {
                              C1 = P.Color1;
                              C2 = P.Color2;
                              break;
                            }
                          }
                          for (FCoHClassicPart &P :
                               H->Progress->Hero.Costume.ClassicParts) {
                            P.Color1 = C1;
                            P.Color2 = C2;
                          }
                          H->Progress->Hero.Costume.PrimaryColor = C1;
                          H->Progress->Hero.Costume.SecondaryColor = C2;
                          H->ApplyCostumeAppearance();
                          bCostumeChanged = true;
                          return FReply::Handled();
                        }),
                        true, 10.f, 30.f)];

  struct FMutablePantsOpt {
    const TCHAR *Label;
    const TCHAR *GeoId;
  };
  static const FMutablePantsOpt MutablePantsOpts[] = {
      {TEXT("SUIT TIGHTS"), TEXT("Tights")},
      {TEXT("TIGHT PANTS"), TEXT("Pants_Pants_Tight")},
      {TEXT("BASIC PANTS"), TEXT("Pants_Pants_Loose")},
      {TEXT("CARGO PANTS"), TEXT("Pants_Loose")},
      {TEXT("BAGGY JEANS"), TEXT("Jeans")},
      {TEXT("BAGGY PANTS"), TEXT("Pants_Pants_Baggy")},
      {TEXT("TUCKED CARGO"), TEXT("Pants_Tucked_In")},
      {TEXT("SKIRT / KILT"), TEXT("Skirt")},
      {TEXT("CLOCKWORK"), TEXT("Clockwork")},
  };
  TSharedRef<SUniformGridPanel> MutablePantsGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 pi = 0; pi < UE_ARRAY_COUNT(MutablePantsOpts); ++pi) {
    const FString GId = MutablePantsOpts[pi].GeoId;
    MutablePantsGrid->AddSlot(pi % 3, pi / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(MutablePantsOpts[pi].Label))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, GId] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress)
            return false;
          const FString Cur = H->Progress->Hero.Costume.MutablePantsGeoId;
          if (GId.Equals(TEXT("Tights"), ESearchCase::IgnoreCase))
            return Cur.IsEmpty() || Cur.Equals(TEXT("Tights"), ESearchCase::IgnoreCase);
          return Cur.Equals(GId, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, GId] {
          if (ACoHHeroCharacter *H = Hero();
              H && H->Progress && H->Progress->bHasRecord) {
            H->Progress->Hero.Costume.bEnabled = true;
            H->Progress->Hero.Costume.MutablePantsGeoId = GId;
            H->ApplyCostumeAppearance();
            bCostumeChanged = true;
            if (F.IsValid()) F->SaveStageCostume();
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
  }

  TSharedRef<SWidget> SuitPage =
      SNew(SScrollBox) +
      SScrollBox::Slot()
          [SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[HQ::Text(
               TEXT("MATERIAL FINISH (PBR FABRIC)"), HQ::Label(11), HQ::Gold())] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[FinishRow] +
           SVerticalBox::Slot().AutoHeight()[ClassicPartsBox.ToSharedRef()] +
           SVerticalBox::Slot().AutoHeight()
               [SNew(SVerticalBox).Visibility_Lambda([IsModularActive] {
                 return IsModularActive() ? EVisibility::Collapsed
                                          : EVisibility::Visible;
               }) +
                SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[HQ::Text(
                    TEXT("SUIT PATTERN"), HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight()[PatternGrid] +
                SVerticalBox::Slot().AutoHeight()
                    [SNew(SVerticalBox).Visibility_Lambda([IsCoHMutableActive] {
                      return IsCoHMutableActive() ? EVisibility::Visible
                                                  : EVisibility::Collapsed;
                    }) +
                     SVerticalBox::Slot().AutoHeight().Padding(
                         0, 12, 0, 6)[HQ::Text(TEXT("PANTS / LEG GEOMETRY"),
                                               HQ::Label(11), HQ::Gold())] +
                     SVerticalBox::Slot().AutoHeight()[MutablePantsGrid]] +
                SVerticalBox::Slot().AutoHeight()
                    [SNew(SVerticalBox).Visibility_Lambda([IsMetaHumanActive] {
                      return IsMetaHumanActive() ? EVisibility::Visible
                                                 : EVisibility::Collapsed;
                    }) +
                     SVerticalBox::Slot().AutoHeight().Padding(
                         0, 12, 0, 4)[HQ::Text(TEXT("NECK COLLAR & FACE MASK"),
                                               HQ::Label(11), HQ::Sky())] +
                     SVerticalBox::Slot().AutoHeight()[CollarMaskGrid]] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 0)
                    [SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8,
                                                                0)[HQ::ButtonT(
                         TAttribute<FText>::CreateLambda([this] {
                           const ACoHHeroCharacter *H = Hero();
                           const bool bBare =
                               H && H->Progress &&
                               H->Progress->Hero.Costume.bBareArms;
                           return FText::FromString(
                               bBare ? TEXT("SLEEVES: BARE ARMS")
                                     : TEXT("SLEEVES: COVERED"));
                         }),
                         HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                           if (ACoHHeroCharacter *H = Hero();
                               H && H->Progress && H->Progress->bHasRecord) {
                             H->Progress->Hero.Costume.bEnabled = true;
                             H->Progress->Hero.Costume
                                 .bCustomBodyUseOriginalMats = false;
                             if (H->Progress->Hero.Costume.SuitStyle <= 0)
                               H->Progress->Hero.Costume.SuitStyle = 1;
                             H->Progress->Hero.Costume.bBareArms =
                                 !H->Progress->Hero.Costume.bBareArms;
                             H->ApplyCostumeAppearance();
                             bCostumeChanged = true;
                           }
                           return FReply::Handled();
                         }),
                         true, 10.f, 30.f)] +
                     SHorizontalBox::Slot().AutoWidth()[HQ::ButtonT(
                         TAttribute<FText>::CreateLambda([this] {
                           const ACoHHeroCharacter *H = Hero();
                           const bool bGlw =
                               H && H->Progress &&
                               H->Progress->Hero.Costume.SuitGlow > 0.2f;
                           return FText::FromString(
                               bGlw ? TEXT("SUIT GLOW: ON")
                                    : TEXT("SUIT GLOW: OFF"));
                         }),
                         HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                           if (ACoHHeroCharacter *H = Hero();
                               H && H->Progress && H->Progress->bHasRecord) {
                             FCoHCostume &Cos = H->Progress->Hero.Costume;
                             Cos.bEnabled = true;
                             Cos.bCustomBodyUseOriginalMats = false;
                             if (Cos.SuitStyle <= 0)
                               Cos.SuitStyle = 1;
                             Cos.SuitGlow = Cos.SuitGlow > 0.2f ? 0.f : 1.8f;
                             H->ApplyCostumeAppearance();
                             bCostumeChanged = true;
                           }
                           return FReply::Handled();
                         }),
                         true, 10.f, 30.f)]] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
                    [SNew(SHorizontalBox) +
                     SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[HQ::ButtonT(
                         TAttribute<FText>::CreateLambda([this] {
                           const ACoHHeroCharacter *H = Hero();
                           const bool bOn =
                               H && H->Progress &&
                               H->Progress->Hero.Costume.bSuitBoots;
                           return FText::FromString(
                               bOn ? TEXT("SUIT BOOTS: ON")
                                   : TEXT("SUIT BOOTS: OFF"));
                         }),
                         HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                           if (ACoHHeroCharacter *H = Hero();
                               H && H->Progress && H->Progress->bHasRecord) {
                             FCoHCostume &Cos = H->Progress->Hero.Costume;
                             Cos.bEnabled = true;
                             Cos.bCustomBodyUseOriginalMats = false;
                             if (Cos.SuitStyle <= 0) Cos.SuitStyle = 1;
                             Cos.bSuitBoots = !Cos.bSuitBoots;
                             H->ApplyCostumeAppearance();
                             bCostumeChanged = true;
                           }
                           return FReply::Handled();
                         }),
                         true, 10.f, 28.f)] +
                     SHorizontalBox::Slot().AutoWidth()[HQ::ButtonT(
                         TAttribute<FText>::CreateLambda([this] {
                           const ACoHHeroCharacter *H = Hero();
                           const bool bOn =
                               H && H->Progress &&
                               H->Progress->Hero.Costume.bSuitGloves;
                           return FText::FromString(
                               bOn ? TEXT("SUIT GLOVES: ON")
                                   : TEXT("SUIT GLOVES: OFF"));
                         }),
                         HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                           if (ACoHHeroCharacter *H = Hero();
                               H && H->Progress && H->Progress->bHasRecord) {
                             FCoHCostume &Cos = H->Progress->Hero.Costume;
                             Cos.bEnabled = true;
                             Cos.bCustomBodyUseOriginalMats = false;
                             if (Cos.SuitStyle <= 0) Cos.SuitStyle = 1;
                             Cos.bSuitGloves = !Cos.bSuitGloves;
                             H->ApplyCostumeAppearance();
                             bCostumeChanged = true;
                           }
                           return FReply::Handled();
                         }),
                         true, 10.f, 28.f)]] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 4)[HQ::Text(
                    TEXT("SUIT PRIMARY COLOR"), HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
                    GearPalette,
                    [this](const FLinearColor &C) {
                      const ACoHHeroCharacter *H = Hero();
                      return H && H->Progress &&
                             H->Progress->Hero.Costume.PrimaryColor.Equals(
                                 C, 0.02f);
                    },
                    [this](const FLinearColor &C) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.bCustomBodyUseOriginalMats =
                            false;
                        if (H->Progress->Hero.Costume.SuitStyle <= 0)
                          H->Progress->Hero.Costume.SuitStyle = 1;
                        H->Progress->Hero.Costume.PrimaryColor = C;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
                SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)[HQ::Text(
                    TEXT("SUIT SECONDARY COLOR"), HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
                    GearPalette,
                    [this](const FLinearColor &C) {
                      const ACoHHeroCharacter *H = Hero();
                      return H && H->Progress &&
                             H->Progress->Hero.Costume.SecondaryColor.Equals(
                                 C, 0.02f);
                    },
                    [this](const FLinearColor &C) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.bCustomBodyUseOriginalMats =
                            false;
                        if (H->Progress->Hero.Costume.SuitStyle <= 0)
                          H->Progress->Hero.Costume.SuitStyle = 1;
                        H->Progress->Hero.Costume.SecondaryColor = C;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })] +
                SVerticalBox::Slot().AutoHeight().Padding(
                    0, 10, 0, 4)[HQ::Text(TEXT("SUIT ACCENT / TRIM COLOR"),
                                          HQ::Label(11), HQ::Sky())] +
                SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
                    GearPalette,
                    [this](const FLinearColor &C) {
                      const ACoHHeroCharacter *H = Hero();
                      return H && H->Progress &&
                             H->Progress->Hero.Costume.AccentColor.Equals(
                                 C, 0.02f);
                    },
                    [this](const FLinearColor &C) {
                      if (ACoHHeroCharacter *H = Hero();
                          H && H->Progress && H->Progress->bHasRecord) {
                        H->Progress->Hero.Costume.bEnabled = true;
                        H->Progress->Hero.Costume.bCustomBodyUseOriginalMats =
                            false;
                        if (H->Progress->Hero.Costume.SuitStyle <= 0)
                          H->Progress->Hero.Costume.SuitStyle = 1;
                        H->Progress->Hero.Costume.AccentColor = C;
                        H->ApplyCostumeAppearance();
                        bCostumeChanged = true;
                      }
                    })]]];

  // ---- Sub-Tab 3: 3D GEAR ----
  static const TCHAR *SlotIds[] = {
      TEXT("head"),  TEXT("shoulders"), TEXT("chest"),
      TEXT("belt"),  TEXT("back"),      TEXT("forearms"),
      TEXT("boots"), TEXT("weapon"),    TEXT("accessory")};
  static const TCHAR *SlotLabels[] = {
      TEXT("HEAD"),  TEXT("SHOULDERS"), TEXT("CHEST"),
      TEXT("BELT"),  TEXT("BACK"),      TEXT("GLOVES"),
      TEXT("BOOTS"), TEXT("WEAPON"),    TEXT("ACCESSORY")};
  TSharedRef<SUniformGridPanel> SlotGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < 9; ++i) {
    const FString Sid = SlotIds[i];
    SlotGrid->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(SlotLabels[i]))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, Sid] {
              return FSlateColor(ActiveGearSlot == Sid ? FLinearColor::White
                                                       : HQ::Muted());
            }),
        TAttribute<bool>::CreateLambda(
            [this, Sid] { return ActiveGearSlot == Sid; }),
        FOnClicked::CreateLambda([this, Sid] {
          ActiveGearSlot = Sid;
          ActiveGearCategory = TEXT("ALL");
          RebuildCostume();
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Sky(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  }

  auto PickGearColor = [this](const FLinearColor &Col, bool bAccent) {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return;
    FCoHCostume &Cos = H->Progress->Hero.Costume;
    Cos.bEnabled = true;
    for (FCoHGearSlot &G : Cos.Gear) {
      if (G.Slot == ActiveGearSlot) {
        if (bAccent)
          G.AccentColor = Col;
        else
          G.Color = Col;
      }
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
  };

  auto MakeGearFitSlider =
      [this](
          const TCHAR *Label, float MinV, float MaxV, float DefaultV,
          const TCHAR *UnitFmt, bool bMirrorLeftRight,
          TFunction<float(const FCoHGearSlot &)> GetFn,
          TFunction<void(FCoHGearSlot &, float)> SetFn) -> TSharedRef<SWidget> {
    const FString Fmt(UnitFmt);
    return SNew(SHorizontalBox) +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(0, 0, 6, 0)[SNew(SBox).WidthOverride(
                   78)[HQ::Text(Label, HQ::Label(10), HQ::Ink())]] +
           SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
               [SNew(SSlider)
                    .MinValue(MinV)
                    .MaxValue(MaxV)
                    .Value_Lambda([this, MinV, MaxV, DefaultV, GetFn] {
                      const ACoHHeroCharacter *H = Hero();
                      if (H && H->Progress) {
                        for (const FCoHGearSlot &G :
                             H->Progress->Hero.Costume.Gear) {
                          if (G.Slot == ActiveGearSlot)
                            return FMath::Clamp(GetFn(G), MinV, MaxV);
                        }
                      }
                      return DefaultV;
                    })
                    .OnValueChanged_Lambda([this, MinV, MaxV, bMirrorLeftRight,
                                            SetFn](float Val) {
                      ACoHHeroCharacter *H = Hero();
                      if (!H || !H->Progress || !H->Progress->bHasRecord)
                        return;
                      const float Clamped = FMath::Clamp(Val, MinV, MaxV);
                      int32 MatchIdx = 0;
                      for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
                        if (G.Slot == ActiveGearSlot) {
                          const bool bFlip =
                              bMirrorLeftRight &&
                              (MatchIdx > 0 || G.Bone.EndsWith(TEXT("R")));
                          SetFn(G, bFlip ? -Clamped : Clamped);
                          ++MatchIdx;
                        }
                      }
                      if (MatchIdx > 0) {
                        H->ApplyCostumeGear();
                        bCostumeChanged = true;
                        AutoSaveActiveGearFitDefault();
                      }
                    })] +
           SHorizontalBox::Slot()
               .AutoWidth()
               .VAlign(VAlign_Center)
               .Padding(6, 0, 0, 0)[SNew(SBox).WidthOverride(
                   48)[SNew(STextBlock)
                           .Font(HQ::Body(11))
                           .ColorAndOpacity(FSlateColor(HQ::Sky()))
                           .Justification(ETextJustify::Right)
                           .Text_Lambda(
                               [this, MinV, MaxV, DefaultV, Fmt, GetFn] {
                                 float V = DefaultV;
                                 const ACoHHeroCharacter *H = Hero();
                                 if (H && H->Progress) {
                                   for (const FCoHGearSlot &G :
                                        H->Progress->Hero.Costume.Gear) {
                                     if (G.Slot == ActiveGearSlot) {
                                       V = FMath::Clamp(GetFn(G), MinV, MaxV);
                                       break;
                                     }
                                   }
                                 }
                                 if (Fmt == TEXT("x"))
                                   return FText::FromString(
                                       FString::Printf(TEXT("%.2fx"), V));
                                 if (Fmt == TEXT("deg"))
                                   return FText::FromString(
                                       FString::Printf(TEXT("%+.0f deg"), V));
                                 return FText::FromString(
                                     FString::Printf(TEXT("%+.1f"), V));
                               })]];
  };

  struct FAttachBoneOpt {
    const TCHAR *Label;
    const TCHAR *Bone;
  };
  static const FAttachBoneOpt AttachBones[] = {
      {TEXT("HEAD"), TEXT("HEAD")},    {TEXT("CHEST"), TEXT("CHEST")},
      {TEXT("WAIST"), TEXT("WAIST")},  {TEXT("HIPS"), TEXT("HIPS")},
      {TEXT("L HAND"), TEXT("HANDL")}, {TEXT("R HAND"), TEXT("HANDR")},
      {TEXT("L ARM"), TEXT("UARML")},  {TEXT("R ARM"), TEXT("UARMR")},
  };
  TSharedRef<SUniformGridPanel> GearBoneGrid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  for (int32 i = 0; i < UE_ARRAY_COUNT(AttachBones); ++i) {
    const FString BName(AttachBones[i].Bone);
    GearBoneGrid->AddSlot(i % 4, i / 4)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(AttachBones[i].Label))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, BName] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress)
            return false;
          for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
            if (G.Slot == ActiveGearSlot)
              return G.Bone.Equals(BName, ESearchCase::IgnoreCase);
          return false;
        }),
        FOnClicked::CreateLambda([this, BName] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord)
            return FReply::Handled();
          bool bChanged = false;
          for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
            if (G.Slot == ActiveGearSlot) {
              G.Bone = BName;
              bChanged = true;
            }
          }
          if (bChanged) {
            H->ApplyCostumeGear();
            bCostumeChanged = true;
            AutoSaveActiveGearFitDefault();
          }
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.42f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 4))];
  }

  // Paired-slot symmetry selector: BOTH / LEFT ONLY / RIGHT ONLY (shoulders,
  // gloves, boots)
  const TCHAR *SideLabels[] = {TEXT("BOTH"), TEXT("LEFT ONLY"),
                               TEXT("RIGHT ONLY")};
  TSharedRef<SHorizontalBox> SideModeRow = SNew(SHorizontalBox);
  for (int32 si = 0; si < 3; ++si) {
    SideModeRow->AddSlot().FillWidth(1).Padding(
        si == 0 ? 0 : 2, 0, si == 2 ? 0 : 2, 0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(SideLabels[si]))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, si] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress)
            return false;
          bool bHasL = false, bHasR = false;
          for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
            if (G.Slot == ActiveGearSlot) {
              if (G.Bone.EndsWith(TEXT("L")))
                bHasL = true;
              if (G.Bone.EndsWith(TEXT("R")))
                bHasR = true;
            }
          }
          if (si == 0)
            return bHasL && bHasR;
          if (si == 1)
            return bHasL && !bHasR;
          return !bHasL && bHasR;
        }),
        FOnClicked::CreateLambda([this, si] {
          ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress || !H->Progress->bHasRecord)
            return FReply::Handled();
          FCoHCostume &Cos = H->Progress->Hero.Costume;
          FCoHGearSlot Template;
          bool bFound = false;
          for (const FCoHGearSlot &G : Cos.Gear) {
            if (G.Slot == ActiveGearSlot) {
              Template = G;
              bFound = true;
              break;
            }
          }
          if (!bFound)
            return FReply::Handled();
          const FString BaseBone = (Template.Bone.EndsWith(TEXT("L")) ||
                                    Template.Bone.EndsWith(TEXT("R")))
                                       ? Template.Bone.LeftChop(1)
                                       : Template.Bone;
          Cos.Gear.RemoveAll([this](const FCoHGearSlot &G) {
            return G.Slot == ActiveGearSlot;
          });
          if (si == 0 || si == 1) {
            FCoHGearSlot L = Template;
            L.Bone = BaseBone + TEXT("L");
            L.Offset.X = FMath::Abs(L.Offset.X);
            Cos.Gear.Add(L);
          }
          if (si == 0 || si == 2) {
            FCoHGearSlot R = Template;
            R.Bone = BaseBone + TEXT("R");
            R.Offset.X = -FMath::Abs(R.Offset.X);
            Cos.Gear.Add(R);
          }
          H->ApplyCostumeGear();
          bCostumeChanged = true;
          AutoSaveActiveGearFitDefault();
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.42f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 4))];
  }

  TSharedRef<SWidget> GearFitPanel =
      SNew(SBorder)
          .BorderImage(HQ::Box(HQ::C(0x071122, .68f), HQ::Sky(.22f), 5.f, 1.f))
          .Padding(FMargin(8, 6))
              [SNew(SVerticalBox) +
               SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                   [SNew(SHorizontalBox) +
                    SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                        [SNew(STextBlock)
                             .Font(HQ::Label(10))
                             .ColorAndOpacity(FSlateColor(HQ::Sky()))
                             .Text_Lambda([this] {
    return FText::FromString(FString::Printf(TEXT("ADJUST GEAR FIT: %s"),
                                             *ActiveGearSlot.ToUpper()));
                             })] +
                    SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
                        [HQ::Button(TEXT("SAVE DEFAULT"), HQ::EBtn::Secondary,
                                    FOnClicked::CreateLambda([this] {
    AutoSaveActiveGearFitDefault(true);
    return FReply::Handled();
                                    }),
                                    true, 8.f, 22.f)] +
                    SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                        [HQ::Button(TEXT("RESET FIT"), HQ::EBtn::Secondary,
                                    FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return FReply::Handled();
    const UCoHGameRules *R =
        F.IsValid() ? F->GetGameInstance()->GetSubsystem<UCoHGameRules>()
                    : nullptr;
    const FString MKey =
        UCoHGameRules::GearFitModelKey(H->Progress->Hero.Costume);
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot) {
        G.Offset = FVector::ZeroVector;
        G.Rotation = FRotator::ZeroRotator;
        G.Scale = FVector(1.f);
        FCoHGearFitDefault SavedDef;
        if (R && R->TryGetGearFitDefault(MKey, G.Id, SavedDef)) {
          const bool bRightMirror = G.Bone.EndsWith(TEXT("R")) &&
                                    (ActiveGearSlot == TEXT("shoulders") ||
                                     ActiveGearSlot == TEXT("forearms") ||
                                     ActiveGearSlot == TEXT("boots"));
          G.Offset = SavedDef.Offset;
          if (bRightMirror)
            G.Offset.X = -SavedDef.Offset.X;
          G.Rotation = SavedDef.Rotation;
          if (bRightMirror)
            G.Rotation.Roll = -SavedDef.Rotation.Roll;
          G.Scale = SavedDef.Scale;
          G.GearInflate = SavedDef.GearInflate;
          G.ConformStrength = SavedDef.ConformStrength;
          G.ConformClearance = SavedDef.ConformClearance;
          G.FitTopWidth = SavedDef.FitTopWidth;
          G.FitBottomWidth = SavedDef.FitBottomWidth;
          G.FitFrontDepth = SavedDef.FitFrontDepth;
          G.FitBackDepth = SavedDef.FitBackDepth;
          G.FitWrapCurve = SavedDef.FitWrapCurve;
        } else {
          G.Offset = FVector::ZeroVector;
          G.Rotation = FRotator::ZeroRotator;
          G.Scale = FVector(1.f);
          G.GearInflate = 0.f;
          G.ConformStrength = 0.f;
          G.ConformClearance = 0.8f;
          G.FitTopWidth = 0.f;
          G.FitBottomWidth = 0.f;
          G.FitFrontDepth = 0.f;
          G.FitBackDepth = 0.f;
          G.FitWrapCurve = 0.f;
        }
      }
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    return FReply::Handled();
                                    }),
                                    true, 8.f, 22.f)]] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
                   [HQ::Selectable(
                       SNew(STextBlock)
                           .Font(HQ::Label(9))
                           .Justification(ETextJustify::Center)
                           .ColorAndOpacity_Lambda([this] {
    return FSlateColor(bAutoSaveGearFitDefaults ? HQ::Gold() : HQ::Muted());
                           })
                           .Text_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    const FString MKey =
        (H && H->Progress)
            ? UCoHGameRules::GearFitModelKey(H->Progress->Hero.Costume)
            : TEXT("Model");
    return FText::FromString(
        FString::Printf(TEXT("AUTO-SAVE MASTER FIT [%s]: %s"), *MKey,
                        bAutoSaveGearFitDefaults ? TEXT("ON") : TEXT("OFF")));
                           }),
                       TAttribute<bool>::CreateLambda(
                           [this] {
    return bAutoSaveGearFitDefaults; }),
                       FOnClicked::CreateLambda([this] {
    bAutoSaveGearFitDefaults = !bAutoSaveGearFitDefaults;
    return FReply::Handled();
                       }),
                       HQ::Box(HQ::C(0x16293d, .85f), HQ::Gold(.9f), 4.f, 1.f),
                       HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                       HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f),
                       FMargin(6, 4))] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 4)
                   [SNew(SVerticalBox)
                        .Visibility_Lambda([this] {
                          const ACoHHeroCharacter *H = Hero();
                          return (H && H->Progress &&
                                  H->Progress->Hero.Costume.BaseModel.Equals(
                                      TEXT("Mutable"), ESearchCase::IgnoreCase))
                                     ? EVisibility::Visible
                                     : EVisibility::Collapsed;
                        }) +
                    SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 3)
                        [HQ::Text(TEXT("MUTABLE MESH CLIPPING (DELETES UNDERLYING SKIN)"),
                                  HQ::Label(9), HQ::Gold())] +
                    SVerticalBox::Slot().AutoHeight()
                        [SNew(SHorizontalBox) +
                         SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 2, 0)
                             [HQ::Selectable(
                                 SNew(STextBlock).Text(FText::FromString(TEXT("CLIP BOOTS"))).Font(HQ::Label(9)).Justification(ETextJustify::Center),
                                 TAttribute<bool>::CreateLambda([this] {
                                   const ACoHHeroCharacter *H = Hero();
                                   if (H && H->Progress)
                                     for (const FCoHMutableParam &P : H->Progress->Hero.Costume.MutableParams)
                                       if (P.Name == TEXT("ClipBoots")) return P.Option == TEXT("On");
                                   return false;
                                 }),
                                 FOnClicked::CreateLambda([this] {
                                   if (ACoHHeroCharacter *H = Hero(); H && H->Progress && H->Progress->bHasRecord) {
                                     auto &MP = H->Progress->Hero.Costume.MutableParams;
                                     FCoHMutableParam *Found = MP.FindByPredicate([](const FCoHMutableParam &P) { return P.Name == TEXT("ClipBoots"); });
                                     if (Found) Found->Option = (Found->Option == TEXT("On")) ? TEXT("Off") : TEXT("On");
                                     else { FCoHMutableParam N; N.Name = TEXT("ClipBoots"); N.Option = TEXT("On"); N.Kind = 0; MP.Add(N); }
                                     H->ApplyCostumeAppearance(); bCostumeChanged = true;
                                   }
                                   return FReply::Handled();
                                 }),
                                 HQ::Box(HQ::Blue(.42f), HQ::Gold(.95f), 4.f, 1.f),
                                 HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                                 HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f), FMargin(3, 4))] +
                         SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 2, 0)
                             [HQ::Selectable(
                                 SNew(STextBlock).Text(FText::FromString(TEXT("CLIP ARMS"))).Font(HQ::Label(9)).Justification(ETextJustify::Center),
                                 TAttribute<bool>::CreateLambda([this] {
                                   const ACoHHeroCharacter *H = Hero();
                                   if (H && H->Progress)
                                     for (const FCoHMutableParam &P : H->Progress->Hero.Costume.MutableParams)
                                       if (P.Name == TEXT("ClipForearms")) return P.Option == TEXT("On");
                                   return false;
                                 }),
                                 FOnClicked::CreateLambda([this] {
                                   if (ACoHHeroCharacter *H = Hero(); H && H->Progress && H->Progress->bHasRecord) {
                                     auto &MP = H->Progress->Hero.Costume.MutableParams;
                                     FCoHMutableParam *Found = MP.FindByPredicate([](const FCoHMutableParam &P) { return P.Name == TEXT("ClipForearms"); });
                                     if (Found) Found->Option = (Found->Option == TEXT("On")) ? TEXT("Off") : TEXT("On");
                                     else { FCoHMutableParam N; N.Name = TEXT("ClipForearms"); N.Option = TEXT("On"); N.Kind = 0; MP.Add(N); }
                                     H->ApplyCostumeAppearance(); bCostumeChanged = true;
                                   }
                                   return FReply::Handled();
                                 }),
                                 HQ::Box(HQ::Blue(.42f), HQ::Gold(.95f), 4.f, 1.f),
                                 HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                                 HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f), FMargin(3, 4))] +
                         SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 2, 0)
                             [HQ::Selectable(
                                 SNew(STextBlock).Text(FText::FromString(TEXT("CLIP HANDS"))).Font(HQ::Label(9)).Justification(ETextJustify::Center),
                                 TAttribute<bool>::CreateLambda([this] {
                                   const ACoHHeroCharacter *H = Hero();
                                   if (H && H->Progress)
                                     for (const FCoHMutableParam &P : H->Progress->Hero.Costume.MutableParams)
                                       if (P.Name == TEXT("ClipHands")) return P.Option == TEXT("On");
                                   return false;
                                 }),
                                 FOnClicked::CreateLambda([this] {
                                   if (ACoHHeroCharacter *H = Hero(); H && H->Progress && H->Progress->bHasRecord) {
                                     auto &MP = H->Progress->Hero.Costume.MutableParams;
                                     FCoHMutableParam *Found = MP.FindByPredicate([](const FCoHMutableParam &P) { return P.Name == TEXT("ClipHands"); });
                                     if (Found) Found->Option = (Found->Option == TEXT("On")) ? TEXT("Off") : TEXT("On");
                                     else { FCoHMutableParam N; N.Name = TEXT("ClipHands"); N.Option = TEXT("On"); N.Kind = 0; MP.Add(N); }
                                     H->ApplyCostumeAppearance(); bCostumeChanged = true;
                                   }
                                   return FReply::Handled();
                                 }),
                                 HQ::Box(HQ::Blue(.42f), HQ::Gold(.95f), 4.f, 1.f),
                                 HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                                 HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f), FMargin(3, 4))] +
                         SHorizontalBox::Slot().FillWidth(1).Padding(2, 0, 0, 0)
                             [HQ::Selectable(
                                 SNew(STextBlock).Text(FText::FromString(TEXT("CLIP HEAD"))).Font(HQ::Label(9)).Justification(ETextJustify::Center),
                                 TAttribute<bool>::CreateLambda([this] {
                                   const ACoHHeroCharacter *H = Hero();
                                   if (H && H->Progress)
                                     for (const FCoHMutableParam &P : H->Progress->Hero.Costume.MutableParams)
                                       if (P.Name == TEXT("ClipHead")) return P.Option == TEXT("On");
                                   return false;
                                 }),
                                 FOnClicked::CreateLambda([this] {
                                   if (ACoHHeroCharacter *H = Hero(); H && H->Progress && H->Progress->bHasRecord) {
                                     auto &MP = H->Progress->Hero.Costume.MutableParams;
                                     FCoHMutableParam *Found = MP.FindByPredicate([](const FCoHMutableParam &P) { return P.Name == TEXT("ClipHead"); });
                                     if (Found) Found->Option = (Found->Option == TEXT("On")) ? TEXT("Off") : TEXT("On");
                                     else { FCoHMutableParam N; N.Name = TEXT("ClipHead"); N.Option = TEXT("On"); N.Kind = 0; MP.Add(N); }
                                     H->ApplyCostumeAppearance(); bCostumeChanged = true;
                                   }
                                   return FReply::Handled();
                                 }),
                                 HQ::Box(HQ::Blue(.42f), HQ::Gold(.95f), 4.f, 1.f),
                                 HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                                 HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f), FMargin(3, 4))]]] +
               SVerticalBox::Slot()
                   .AutoHeight()
                   .Padding(0, 2, 0, 4)[SNew(SVerticalBox)
                                            .Visibility_Lambda([this] {
    const bool bPaired = ActiveGearSlot == TEXT("shoulders") ||
                         ActiveGearSlot == TEXT("forearms") ||
                         ActiveGearSlot == TEXT("boots");
    return bPaired ? EVisibility::Collapsed : EVisibility::Visible;
                                            }) +
                                        SVerticalBox::Slot()
                                            .AutoHeight()
                                            .Padding(0, 0, 0, 3)
                                                [HQ::Text(TEXT("ATTACH BONE"),
                                                          HQ::Label(9),
                                                          HQ::Muted())] +
                                        SVerticalBox::Slot()
                                            .AutoHeight()[GearBoneGrid]] +
               SVerticalBox::Slot()
                   .AutoHeight()
                   .Padding(0, 2, 0, 4)[SNew(SVerticalBox)
                                            .Visibility_Lambda([this] {
    const bool bPaired = ActiveGearSlot == TEXT("shoulders") ||
                         ActiveGearSlot == TEXT("forearms") ||
                         ActiveGearSlot == TEXT("boots");
    return bPaired ? EVisibility::Visible : EVisibility::Collapsed;
                                            }) +
                                        SVerticalBox::Slot()
                                            .AutoHeight()
                                            .Padding(0, 0, 0, 3)
                                                [HQ::Text(TEXT("SIDE / SYMMETRY"),
                                                          HQ::Label(9),
                                                          HQ::Muted())] +
                                        SVerticalBox::Slot()
                                            .AutoHeight()[SideModeRow]] +
               // Cloth Simulation + Original Texture toggles for custom 3D objects
               SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 4)
                   [SNew(SHorizontalBox) +
                    SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 3, 0)
                        [HQ::Selectable(
                            SNew(STextBlock)
                                .Font(HQ::Label(9))
                                .Justification(ETextJustify::Center)
                                .ColorAndOpacity_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    bool bCloth = false;
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot) {
          bCloth = G.bSimulateCloth;
          break;
        }
    return FSlateColor(bCloth ? HQ::Gold() : HQ::Ink());
                                })
                                .Text_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    bool bCloth = false;
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot) {
          bCloth = G.bSimulateCloth;
          break;
        }
    return FText::FromString(bCloth ? TEXT("CLOTH SIM: ON")
                                    : TEXT("CLOTH SIM: OFF"));
                                }),
                            TAttribute<bool>::CreateLambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot)
          return G.bSimulateCloth;
    return false;
                            }),
                            FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return FReply::Handled();
    bool bNowOn = false;
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot) {
        G.bSimulateCloth = !G.bSimulateCloth;
        bNowOn = G.bSimulateCloth;
      }
    }
    // Auto-enable gentle Breeze on pedestal when turning Cloth Sim on so user
    // sees motion immediately!
    if (bNowOn && F.IsValid())
      if (ACoHHeroStage *St = F->Stage(); St && St->WindPresetIndex() == 0)
        St->SetWindPreset(1);
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    AutoSaveActiveGearFitDefault();
    return FReply::Handled();
                            }),
                            HQ::Box(HQ::C(0x16293d, .85f), HQ::Gold(.95f), 4.f, 1.f),
                            HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                            HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f),
                            FMargin(4, 5))] +
                    SHorizontalBox::Slot().FillWidth(1).Padding(3, 0, 0, 0)
                        [HQ::Selectable(
                            SNew(STextBlock)
                                .Font(HQ::Label(9))
                                .Justification(ETextJustify::Center)
                                .Text_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    bool bOrig = true;
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot) {
          bOrig = G.bUseOriginalTexture;
          break;
        }
    return FText::FromString(bOrig ? TEXT("TEX: ORIGINAL")
                                   : TEXT("TEX: TINTABLE"));
                                }),
                            TAttribute<bool>::CreateLambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot)
          return G.bUseOriginalTexture;
    return true;
                            }),
                            FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return FReply::Handled();
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot)
        G.bUseOriginalTexture = !G.bUseOriginalTexture;
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    return FReply::Handled();
                            }),
                            HQ::Box(HQ::Blue(.38f), HQ::Sky(.9f), 4.f, 1.f),
                            HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                            HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f),
                            FMargin(4, 5))]] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [SNew(SBox)
                        .Visibility_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot && G.bSimulateCloth)
          return EVisibility::Visible;
    return EVisibility::Collapsed;
                        })[MakeGearFitSlider(
                            TEXT("STIFFNESS"), 0.15f, 0.90f, 0.45f, TEXT("x"),
                            false,
                            [](const FCoHGearSlot &G) {
    return G.ClothStiffness; },
                            [](FCoHGearSlot &G, float V) {
    G.ClothStiffness = V;
                            })]] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [SNew(SHorizontalBox) +
                    SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
                        [HQ::Selectable(
                            SNew(STextBlock)
                                .Font(HQ::Label(9))
                                .Justification(ETextJustify::Center)
                                .ColorAndOpacity_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    bool bOn = false;
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot) {
          bOn = G.bTuckBodyUnder || G.bHideBodyUnder;
          break;
        }
    return FSlateColor(bOn ? HQ::Gold() : HQ::Ink());
                                })
                                .Text_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot) {
          if (G.bTuckBodyUnder)
            return FText::FromString(TEXT("ANTI-CLIP: TUCK SKIN"));
          if (G.bHideBodyUnder)
            return FText::FromString(TEXT("ANTI-CLIP: HIDE BODY"));
          break;
        }
    return FText::FromString(TEXT("ANTI-CLIP: OFF"));
                                }),
                            TAttribute<bool>::CreateLambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot)
          return G.bTuckBodyUnder || G.bHideBodyUnder;
    return false;
                            }),
                            FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress || !H->Progress->bHasRecord)
      return FReply::Handled();
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot) {
        // Cycle: OFF -> TUCK SKIN (no holes!) -> HIDE BODY (ellipsoid) -> OFF
        if (!G.bTuckBodyUnder && !G.bHideBodyUnder) {
          G.bTuckBodyUnder = true;
          G.bHideBodyUnder = false;
          if (G.HideBodyMargin > 2.2f || G.HideBodyMargin < 0.2f)
            G.HideBodyMargin = 0.7f;
        } else if (G.bTuckBodyUnder) {
          G.bTuckBodyUnder = false;
          G.bHideBodyUnder = true;
          G.HideBodyMargin = 1.2f;
        } else {
          G.bTuckBodyUnder = false;
          G.bHideBodyUnder = false;
        }
      }
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    AutoSaveActiveGearFitDefault();
    return FReply::Handled();
                            }),
                            HQ::Box(HQ::C(0x16293d, .85f), HQ::Gold(.95f), 4.f, 1.f),
                            HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f, 1.f),
                            HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f),
                            FMargin(8, 5))] +
                    SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                        [SNew(SBox)
                             .Visibility_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot && (G.bTuckBodyUnder || G.bHideBodyUnder))
          return EVisibility::Visible;
    return EVisibility::Collapsed;
                             })[MakeGearFitSlider(
                                 TEXT("DEPTH"), -1.f, 4.f, 0.7f, TEXT("cm"),
                                 false,
                                 [](const FCoHGearSlot &G) {
    return G.HideBodyMargin;
                                 },
                                 [](FCoHGearSlot &G, float V) {
    G.HideBodyMargin = V;
                                 })]]] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("INFLATE"), -0.3f, 1.8f, 0.f, TEXT("cm"), false,
                       [](const FCoHGearSlot &G) {
    return G.GearInflate; },
                       [](FCoHGearSlot &G, float V) {
    G.GearInflate = V; })] +
               // ---- LIVE AUTO-CONFORM & REGIONAL STRAP/FIT SCULPTING ----
               SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 2)
                   [SNew(SHorizontalBox) +
                    SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)
                        [HQ::Selectable(
                            SNew(STextBlock)
                                .Text_Lambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot && G.ConformStrength > 0.05f)
          return FText::FromString(TEXT("AUTO-CONFORM: ON"));
    return FText::FromString(TEXT("AUTO-CONFORM TO BODY"));
                                })
                                .Font(HQ::Label(10))
                                .Justification(ETextJustify::Center),
                            TAttribute<bool>::CreateLambda([this] {
    const ACoHHeroCharacter *H = Hero();
    if (H && H->Progress)
      for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
        if (G.Slot == ActiveGearSlot)
          return G.ConformStrength > 0.05f;
    return false;
                            }),
                            FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress)
      return FReply::Handled();
    bool bAnyOn = false;
    for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
      if (G.Slot == ActiveGearSlot && G.ConformStrength > 0.05f)
        bAnyOn = true;
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot) {
        G.ConformStrength = bAnyOn ? 0.f : 1.0f;
        if (!bAnyOn && G.ConformClearance < 0.1f)
          G.ConformClearance = 0.8f;
      }
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    AutoSaveActiveGearFitDefault();
    return FReply::Handled();
                            }),
                            HQ::Box(HQ::C(0x16293d, .85f), HQ::Gold(.95f), 4.f,
                                    1.f),
                            HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.28f), 4.f,
                                    1.f),
                            HQ::Box(HQ::Blue(.2f), HQ::Sky(.55f), 4.f, 1.f),
                            FMargin(8, 5))] +
                    SHorizontalBox::Slot().AutoWidth()
                        [HQ::Selectable(
                            SNew(STextBlock)
                                .Text(FText::FromString(TEXT("RESET FIT")))
                                .Font(HQ::Label(10)),
                            TAttribute<bool>::CreateLambda([] {
    return false; }),
                            FOnClicked::CreateLambda([this] {
    ACoHHeroCharacter *H = Hero();
    if (!H || !H->Progress)
      return FReply::Handled();
    for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear) {
      if (G.Slot == ActiveGearSlot) {
        G.ConformStrength = 0.f;
        G.ConformClearance = 0.8f;
        G.FitTopWidth = 0.f;
        G.FitBottomWidth = 0.f;
        G.FitFrontDepth = 0.f;
        G.FitBackDepth = 0.f;
        G.FitWrapCurve = 0.f;
      }
    }
    H->ApplyCostumeGear();
    bCostumeChanged = true;
    return FReply::Handled();
                            }),
                            HQ::Box(HQ::Blue(.25f), HQ::Gold(.8f), 4.f, 1.f),
                            HQ::Box(HQ::C(0x0b162a, .65f), HQ::Sky(.22f), 4.f,
                                    1.f),
                            HQ::Box(HQ::Blue(.2f), HQ::Sky(.5f), 4.f, 1.f),
                            FMargin(8, 5))]] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("CONFORM"), 0.f, 1.f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.ConformStrength; },
                       [](FCoHGearSlot &G, float V) {
    G.ConformStrength = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("CLEARANCE"), -0.5f, 3.5f, 0.8f, TEXT("cm"), false,
                       [](const FCoHGearSlot &G) {
    return G.ConformClearance; },
                       [](FCoHGearSlot &G, float V) {
    G.ConformClearance = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("TOP / STRAPS"), -0.45f, 0.45f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.FitTopWidth; },
                       [](FCoHGearSlot &G, float V) {
    G.FitTopWidth = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("BOT / WAIST"), -0.45f, 0.45f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.FitBottomWidth; },
                       [](FCoHGearSlot &G, float V) {
    G.FitBottomWidth = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("FRONT DEPTH"), -0.45f, 0.45f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.FitFrontDepth; },
                       [](FCoHGearSlot &G, float V) {
    G.FitFrontDepth = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("BACK / STRAPS"), -0.45f, 0.45f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.FitBackDepth; },
                       [](FCoHGearSlot &G, float V) {
    G.FitBackDepth = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("WRAP CURVE"), -0.55f, 0.55f, 0.f, TEXT(""), false,
                       [](const FCoHGearSlot &G) {
    return G.FitWrapCurve; },
                       [](FCoHGearSlot &G, float V) {
    G.FitWrapCurve = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("UP / DOWN"), -30.f, 30.f, 0.f, TEXT("cm"), false,
                       [](const FCoHGearSlot &G) {
    return G.Offset.Z; },
                       [](FCoHGearSlot &G, float V) {
    G.Offset.Z = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("FWD / BACK"), -30.f, 30.f, 0.f, TEXT("cm"), false,
                       [](const FCoHGearSlot &G) {
    return G.Offset.Y; },
                       [](FCoHGearSlot &G, float V) {
    G.Offset.Y = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("LEFT / RIGHT"), -25.f, 25.f, 0.f, TEXT("cm"), true,
                       [](const FCoHGearSlot &G) {
    return G.Offset.X; },
                       [](FCoHGearSlot &G, float V) {
    G.Offset.X = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("SCALE"), 0.20f, 3.00f, 1.f, TEXT("x"), false,
                       [](const FCoHGearSlot &G) {
    const float sx = G.Scale.X > 0.01f ? G.Scale.X : 1.f;
    const float sy = G.Scale.Y > 0.01f ? G.Scale.Y : 1.f;
    const float sz = G.Scale.Z > 0.01f ? G.Scale.Z : 1.f;
    return (sx + sy + sz) / 3.f;
                       },
                       [](FCoHGearSlot &G, float V) {
    G.Scale = FVector(V); })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("WIDTH (X)"), 0.20f, 3.00f, 1.f, TEXT("x"), false,
                       [](const FCoHGearSlot &G) {
    return G.Scale.X > 0.01f ? G.Scale.X : 1.f;
                       },
                       [](FCoHGearSlot &G, float V) {
    if (G.Scale.Y <= 0.01f)
      G.Scale.Y = 1.f;
    if (G.Scale.Z <= 0.01f)
      G.Scale.Z = 1.f;
    G.Scale.X = V;
                       })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("DEPTH (Y)"), 0.20f, 3.00f, 1.f, TEXT("x"), false,
                       [](const FCoHGearSlot &G) {
    return G.Scale.Y > 0.01f ? G.Scale.Y : 1.f;
                       },
                       [](FCoHGearSlot &G, float V) {
    if (G.Scale.X <= 0.01f)
      G.Scale.X = 1.f;
    if (G.Scale.Z <= 0.01f)
      G.Scale.Z = 1.f;
    G.Scale.Y = V;
                       })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("HEIGHT (Z)"), 0.20f, 3.00f, 1.f, TEXT("x"), false,
                       [](const FCoHGearSlot &G) {
    return G.Scale.Z > 0.01f ? G.Scale.Z : 1.f;
                       },
                       [](FCoHGearSlot &G, float V) {
    if (G.Scale.X <= 0.01f)
      G.Scale.X = 1.f;
    if (G.Scale.Y <= 0.01f)
      G.Scale.Y = 1.f;
    G.Scale.Z = V;
                       })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("TILT"), -90.f, 90.f, 0.f, TEXT("deg"), false,
                       [](const FCoHGearSlot &G) {
    return G.Rotation.Pitch; },
                       [](FCoHGearSlot &G, float V) {
    G.Rotation.Pitch = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("TURN"), -180.f, 180.f, 0.f, TEXT("deg"), false,
                       [](const FCoHGearSlot &G) {
    return G.Rotation.Yaw; },
                       [](FCoHGearSlot &G, float V) {
    G.Rotation.Yaw = V; })] +
               SVerticalBox::Slot().AutoHeight().Padding(0, 2)
                   [MakeGearFitSlider(
                       TEXT("ROLL"), -90.f, 90.f, 0.f, TEXT("deg"), true,
                       [](const FCoHGearSlot &G) {
    return G.Rotation.Roll; },
                       [](FCoHGearSlot &G, float V) {
    G.Rotation.Roll = V; })]];

  TSharedRef<SWidget> GearPage =
      SNew(SScrollBox) +
      SScrollBox::Slot()
          [SNew(SVerticalBox) +
           SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)[HQ::Text(
               TEXT("MODULAR GEAR SLOT"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[SlotGrid] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[HQ::Button(
               TEXT("+  IMPORT 3D OBJECT (.GLB / .OBJ / .FBX)"),
               HQ::EBtn::Primary, FOnClicked::CreateLambda([this] {
                 FString SelectedPath;
                 if (!FCoHCustomMeshLoader::Open3DFileDialog(SelectedPath))
                   return FReply::Handled();
                 FString NewId, NewCustomFile, Err;
                 if (FCoHCustomMeshLoader::ImportCustomGearFile(
                         SelectedPath, ActiveGearSlot, NewId, NewCustomFile,
                         Err)) {
                   CachedGearIds.AddUnique(NewId);
                   CachedGearIds.Sort();
                   EquipGearId(NewId);
                   GearImportStatus = FString::Printf(
                       TEXT("Imported %s into %s! Adjust Fit or toggle "
                            "Cloth Sim below."),
                       *FPaths::GetCleanFilename(SelectedPath),
                       *ActiveGearSlot.ToUpper());
                   RebuildCostume();
                 } else {
                   GearImportStatus = Err;
                 }
                 return FReply::Handled();
               }),
               true, 11.f, 34.f)] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 0, 0, 6)[SNew(STextBlock)
                               .Visibility_Lambda([this] {
                                 return GearImportStatus.IsEmpty()
                                            ? EVisibility::Collapsed
                                            : EVisibility::Visible;
                               })
                               .Font(HQ::Body(11))
                               .ColorAndOpacity(FSlateColor(HQ::Gold()))
                               .AutoWrapText(true)
                               .Text_Lambda([this] {
                                 return FText::FromString(GearImportStatus);
                               })] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 4, 0, 8)[SAssignNew(CostumePieceRows, SVerticalBox)] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 8)[GearFitPanel] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 4)[HQ::Text(
               TEXT("GEAR PRIMARY COLOR"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
               GearPalette,
               [this](const FLinearColor &C) {
                 const ACoHHeroCharacter *H = Hero();
                 if (!H || !H->Progress)
                   return false;
                 for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
                   if (G.Slot == ActiveGearSlot)
                     return G.Color.Equals(C, 0.02f);
                 return false;
               },
               [PickGearColor](const FLinearColor &C) {
                 PickGearColor(C, false);
               })] +
           SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 4)[HQ::Text(
               TEXT("GEAR ACCENT / GLOW COLOR"), HQ::Label(11), HQ::Sky())] +
           SVerticalBox::Slot().AutoHeight()[BuildSwatchRow(
               GearPalette,
               [this](const FLinearColor &C) {
                 const ACoHHeroCharacter *H = Hero();
                 if (!H || !H->Progress)
                   return false;
                 for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
                   if (G.Slot == ActiveGearSlot)
                     return G.AccentColor.Equals(C, 0.02f);
                 return false;
               },
               [PickGearColor](const FLinearColor &C) {
                 PickGearColor(C, true);
               })] +
           SVerticalBox::Slot().AutoHeight().Padding(
               0, 12, 0,
               0)[SNew(SHorizontalBox) +
                  SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8,
                                                             0)[HQ::ButtonT(
                      TAttribute<FText>::CreateLambda([this] {
                        const ACoHHeroCharacter *H = Hero();
                        bool bOn = false;
                        if (H && H->Progress)
                          for (const FCoHGearSlot &G :
                               H->Progress->Hero.Costume.Gear)
                            if (G.Slot == ActiveGearSlot) {
                              bOn = G.Emissive > 0.5f;
                              break;
                            }
                        return FText::FromString(bOn ? TEXT("GEAR GLOW: ON")
                                                     : TEXT("GEAR GLOW: OFF"));
                      }),
                      HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                        ACoHHeroCharacter *H = Hero();
                        if (!H || !H->Progress || !H->Progress->bHasRecord)
                          return FReply::Handled();
                        for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
                          if (G.Slot == ActiveGearSlot)
                            G.Emissive = G.Emissive > 0.5f ? 0.f : 2.5f;
                        H->ApplyCostumeGear();
                        bCostumeChanged = true;
                        return FReply::Handled();
                      }),
                      true, 11.f, 32.f)] +
                  SHorizontalBox::Slot().AutoWidth()[HQ::ButtonT(
                      TAttribute<FText>::CreateLambda([this] {
                        const ACoHHeroCharacter *H = Hero();
                        bool bMet = false;
                        if (H && H->Progress)
                          for (const FCoHGearSlot &G :
                               H->Progress->Hero.Costume.Gear)
                            if (G.Slot == ActiveGearSlot) {
                              bMet = G.Metallic > 0.6f;
                              break;
                            }
                        return FText::FromString(bMet ? TEXT("FINISH: METALLIC")
                                                      : TEXT("FINISH: MATTE"));
                      }),
                      HQ::EBtn::Secondary, FOnClicked::CreateLambda([this] {
                        ACoHHeroCharacter *H = Hero();
                        if (!H || !H->Progress || !H->Progress->bHasRecord)
                          return FReply::Handled();
                        for (FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
                          if (G.Slot == ActiveGearSlot)
                            G.Metallic = G.Metallic > 0.6f ? 0.20f : 0.88f;
                        H->ApplyCostumeGear();
                        bCostumeChanged = true;
                        return FReply::Handled();
                      }),
                      true, 11.f, 32.f)]]];

  return SNew(SVerticalBox) +
         SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)[SubTabBar] +
         SVerticalBox::Slot().FillHeight(
             1)[SNew(SWidgetSwitcher).WidgetIndex_Lambda([this] {
           return CostumeSubTab;
         }) + SWidgetSwitcher::Slot()[BodyPage] +
                SWidgetSwitcher::Slot()[FaceHairPage] +
                SWidgetSwitcher::Slot()[SuitPage] +
                SWidgetSwitcher::Slot()[GearPage]] +
         SVerticalBox::Slot().AutoHeight().Padding(
             0, 12, 0,
             0)[SNew(SHorizontalBox) +
                SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                    TEXT("SAVE COSTUME TO HERO FILE"), HQ::EBtn::Primary,
                    FOnClicked::CreateLambda([this] {
                      if (F.IsValid())
                        F->SaveStageCostume();
                      bCostumeChanged = false;
                      return FReply::Handled();
                    }),
                    TAttribute<bool>::CreateLambda(
                        [this] { return bCostumeChanged; }),
                    12.f, 38.f)] +
                SHorizontalBox::Slot()
                    .FillWidth(1)
                    .VAlign(VAlign_Center)
                    .Padding(12, 0, 0, 0)
                        [SNew(STextBlock)
                             .Font(HQ::Body(12))
                             .ColorAndOpacity(FSlateColor(HQ::Dim()))
                             .AutoWrapText(true)
                             .Text_Lambda([this] {
                               return FText::FromString(
                                   bCostumeChanged
                                       ? TEXT("Unsaved edits (Call also saves)")
                                       : TEXT("Saved to Saved/Heroes"));
                             })]];
}

void SCoHTerminal::NormalizeCostumeSubTab() {
  const ACoHHeroCharacter *H = Hero();
  const FString Mode =
      (H && H->Progress) ? H->Progress->Hero.Costume.BaseModel : FString();
  const bool bMetaHuman =
      Mode.Equals(TEXT("MetaHuman"), ESearchCase::IgnoreCase);
  const bool bClassic = Mode.IsEmpty();
  if ((CostumeSubTab == 1 && !bMetaHuman) || (CostumeSubTab == 2 && bClassic)) {
    CostumeSubTab = 0;
    if (F.IsValid())
      if (ACoHHeroStage *St = F->Stage())
        St->SetCameraFocus(false);
  }
}

void SCoHTerminal::AutoSaveActiveGearFitDefault(bool bForceSave) {
  if (!bAutoSaveGearFitDefaults && !bForceSave)
    return;
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Progress || !H->Progress->bHasRecord || !F.IsValid())
    return;
  const UCoHGameRules *R = F->GetGameInstance()->GetSubsystem<UCoHGameRules>();
  if (!R)
    return;

  const FCoHCostume &Cos = H->Progress->Hero.Costume;
  const FCoHGearSlot *Primary = nullptr;
  bool bHasL = false, bHasR = false;
  for (const FCoHGearSlot &G : Cos.Gear) {
    if (G.Slot == ActiveGearSlot) {
      if (!Primary || G.Bone.EndsWith(TEXT("L")))
        Primary = &G;
      if (G.Bone.EndsWith(TEXT("L")))
        bHasL = true;
      if (G.Bone.EndsWith(TEXT("R")))
        bHasR = true;
    }
  }
  if (!Primary || Primary->Id.IsEmpty())
    return;

  const bool bPaired = ActiveGearSlot == TEXT("shoulders") ||
                       ActiveGearSlot == TEXT("forearms") ||
                       ActiveGearSlot == TEXT("boots");
  FCoHGearFitDefault Def;
  Def.Bone = Primary->Bone;
  Def.SideMode = !bPaired ? 0 : (bHasL && bHasR ? 0 : (bHasL ? 1 : 2));
  Def.Offset = Primary->Offset;
  Def.Rotation = Primary->Rotation;
  // Normalize right-only mirror sign so Left/Both restores symmetrically
  if (bPaired && !bHasL && bHasR) {
    Def.Offset.X = -Def.Offset.X;
    Def.Rotation.Roll = -Def.Rotation.Roll;
  }
  Def.Scale = Primary->Scale;
  Def.GearInflate = Primary->GearInflate;
  Def.bSimulateCloth = Primary->bSimulateCloth;
  Def.ClothStiffness = Primary->ClothStiffness;
  Def.bHideBodyUnder = Primary->bHideBodyUnder;
  Def.bTuckBodyUnder = Primary->bTuckBodyUnder;
  Def.HideBodyMargin = Primary->HideBodyMargin;
  Def.ConformStrength = Primary->ConformStrength;
  Def.ConformClearance = Primary->ConformClearance;
  Def.FitTopWidth = Primary->FitTopWidth;
  Def.FitBottomWidth = Primary->FitBottomWidth;
  Def.FitFrontDepth = Primary->FitFrontDepth;
  Def.FitBackDepth = Primary->FitBackDepth;
  Def.FitWrapCurve = Primary->FitWrapCurve;

  const FString ModelKey = UCoHGameRules::GearFitModelKey(Cos);
  R->SaveGearFitDefault(ModelKey, Primary->Id, Def);
}

void SCoHTerminal::EquipGearId(const FString &Id) {
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Progress || !H->Progress->bHasRecord)
    return;
  FCoHCostume &Cos = H->Progress->Hero.Costume;
  Cos.bEnabled = true;

  FLinearColor PrevColor(0.12f, 0.30f, 0.80f, 1.f);
  FLinearColor PrevAccent(0.95f, 0.80f, 0.20f, 1.f);
  float PrevMetallic = 0.55f, PrevEmissive = 1.2f;
  for (const FCoHGearSlot &G : Cos.Gear) {
    if (G.Slot == ActiveGearSlot) {
      PrevColor = G.Color;
      PrevAccent = G.AccentColor;
      PrevMetallic = G.Metallic;
      PrevEmissive = G.Emissive;
      break;
    }
  }
  Cos.Gear.RemoveAll(
      [this](const FCoHGearSlot &G) { return G.Slot == ActiveGearSlot; });

  if (!Id.IsEmpty()) {
    const bool bIsCustom =
        Id.StartsWith(TEXT("custom:"), ESearchCase::IgnoreCase);
    const FString CustomFile = bIsCustom ? Id.Mid(7) : FString();
    const FString LowId = Id.ToLower();
    const bool bAutoCloth =
        LowId.Contains(TEXT("cape")) || LowId.Contains(TEXT("cloak")) ||
        LowId.Contains(TEXT("mantle")) || LowId.Contains(TEXT("cloth")) ||
        LowId.Contains(TEXT("scarf")) || LowId.Contains(TEXT("skirt")) ||
        LowId.Contains(TEXT("banner"));

    auto AddPieceRot = [&](const FString &Bone, const FVector &Offset,
                           const FRotator &Rot) {
      FCoHGearSlot N;
      N.Slot = ActiveGearSlot;
      N.Id = Id;
      N.CustomFile = CustomFile;
      N.bUseOriginalTexture = true;
      N.bSimulateCloth = bAutoCloth;
      N.ClothStiffness = 0.45f;
      const bool bOpenHeadgear =
          ActiveGearSlot == TEXT("head") &&
          (LowId.Contains(TEXT("cowl")) || LowId.Contains(TEXT("mask")) ||
           LowId.Contains(TEXT("goggles")) || LowId.Contains(TEXT("domino")) ||
           LowId.Contains(TEXT("phantom")));
      N.bTuckBodyUnder = bOpenHeadgear;
      N.bHideBodyUnder =
          !bOpenHeadgear && (ActiveGearSlot == TEXT("boots") ||
                             ActiveGearSlot == TEXT("forearms") ||
                             ActiveGearSlot == TEXT("head"));
      N.HideBodyMargin = bOpenHeadgear ? 0.65f : 1.4f;
      N.GearInflate = bOpenHeadgear ? 0.15f : 0.0f;
      N.Bone = Bone;
      N.Offset = Offset;
      N.Rotation = Rot;
      N.Color = PrevColor;
      N.AccentColor = PrevAccent;
      N.Metallic = PrevMetallic;
      N.Emissive = PrevEmissive;
      Cos.Gear.Add(N);
    };
    auto AddPiece = [&](const FString &Bone, const FVector &Offset) {
      AddPieceRot(Bone, Offset, FRotator::ZeroRotator);
    };

    if (ActiveGearSlot == TEXT("shoulders")) {
      AddPiece(TEXT("UARML"), FVector::ZeroVector);
      AddPiece(TEXT("UARMR"), FVector::ZeroVector);
    } else if (ActiveGearSlot == TEXT("forearms")) {
      if (Id.Equals(TEXT("bracer_tech"), ESearchCase::IgnoreCase)) {
        AddPiece(TEXT("LARML"), FVector(12.f, 0.f, 0.f));
        AddPiece(TEXT("LARMR"), FVector(-12.f, 0.f, 0.f));
      } else {
        // ApplyCostumeGear aligns vertical Tripo/Trellis bracers directly onto the
        // exact ref-pose Elbow->Wrist axis symmetrically Left<->Right!
        AddPiece(TEXT("LARML"), FVector::ZeroVector);
        AddPiece(TEXT("LARMR"), FVector::ZeroVector);
      }
    } else if (ActiveGearSlot == TEXT("boots")) {
      const bool bFullBoot =
          bIsCustom ||
          Id.Contains(TEXT("boot_combat"), ESearchCase::IgnoreCase) ||
          Id.Contains(TEXT("tripo_boots"), ESearchCase::IgnoreCase) ||
          Id.Contains(TEXT("boot_tripo"), ESearchCase::IgnoreCase) ||
          Id.Contains(TEXT("boot_trellis"), ESearchCase::IgnoreCase);
      AddPiece(bFullBoot ? TEXT("FOOTL") : TEXT("CALFL"), FVector::ZeroVector);
      AddPiece(bFullBoot ? TEXT("FOOTR") : TEXT("CALFR"), FVector::ZeroVector);
    } else if (ActiveGearSlot == TEXT("head")) {
      AddPiece(TEXT("HEAD"), FVector::ZeroVector);
    } else if (ActiveGearSlot == TEXT("belt")) {
      AddPiece(TEXT("WAIST"), FVector::ZeroVector);
    } else if (ActiveGearSlot == TEXT("weapon")) {
      AddPiece(TEXT("HANDR"), FVector::ZeroVector);
    } else if (ActiveGearSlot == TEXT("back")) {
      AddPiece(TEXT("CHEST"),
               bIsCustom ? FVector(0.f, -18.f, 18.f) : FVector::ZeroVector);
    } else {
      AddPiece(TEXT("CHEST"), FVector::ZeroVector);
    }

    if (bAutoCloth && F.IsValid()) {
      if (ACoHHeroStage *St = F->Stage(); St && St->WindPresetIndex() == 0)
        St->SetWindPreset(1);
    }

    // Apply saved master per-model default fit
    // (Content/CoH/Data/gear_fit_defaults.json) if calibrated!
    if (F.IsValid()) {
      if (const UCoHGameRules *R =
              F->GetGameInstance()->GetSubsystem<UCoHGameRules>()) {
        FCoHGearFitDefault SavedFit;
        const FString MKey = UCoHGameRules::GearFitModelKey(Cos);
        if (R->TryGetGearFitDefault(MKey, Id, SavedFit)) {
          const bool bPaired = ActiveGearSlot == TEXT("shoulders") ||
                               ActiveGearSlot == TEXT("forearms") ||
                               ActiveGearSlot == TEXT("boots");
          if (bPaired && (SavedFit.SideMode == 1 || SavedFit.SideMode == 2)) {
            const FString KeepSuffix =
                (SavedFit.SideMode == 1) ? TEXT("L") : TEXT("R");
            Cos.Gear.RemoveAll([&](const FCoHGearSlot &G) {
              return G.Slot == ActiveGearSlot && !G.Bone.EndsWith(KeepSuffix);
            });
          }
          for (FCoHGearSlot &G : Cos.Gear) {
            if (G.Slot == ActiveGearSlot) {
              if (!bPaired && !SavedFit.Bone.IsEmpty())
                G.Bone = SavedFit.Bone;
              const bool bRightMirror = bPaired && G.Bone.EndsWith(TEXT("R"));
              G.Offset = SavedFit.Offset;
              if (bRightMirror)
                G.Offset.X = -SavedFit.Offset.X;
              G.Rotation = SavedFit.Rotation;
              if (bRightMirror)
                G.Rotation.Roll = -SavedFit.Rotation.Roll;
              G.Scale = SavedFit.Scale;
              G.GearInflate = SavedFit.GearInflate;
              G.bSimulateCloth = SavedFit.bSimulateCloth;
              G.ClothStiffness = SavedFit.ClothStiffness;
              G.bHideBodyUnder = SavedFit.bHideBodyUnder;
              G.bTuckBodyUnder = SavedFit.bTuckBodyUnder;
              G.HideBodyMargin = SavedFit.HideBodyMargin;
              G.ConformStrength = SavedFit.ConformStrength;
              G.ConformClearance = SavedFit.ConformClearance;
              G.FitTopWidth = SavedFit.FitTopWidth;
              G.FitBottomWidth = SavedFit.FitBottomWidth;
              G.FitFrontDepth = SavedFit.FitFrontDepth;
              G.FitBackDepth = SavedFit.FitBackDepth;
              G.FitWrapCurve = SavedFit.FitWrapCurve;
            }
          }
        }
      }
    }
  }
  H->ApplyCostumeGear();
  bCostumeChanged = true;
}

void SCoHTerminal::RebuildCostume() {
  // Auto-upgrade any legacy empty-BaseModel hero into full CLASSIC COH
  // (CoHModular) creator
  if (ACoHHeroCharacter *H0 = Hero();
      H0 && H0->Progress && H0->Progress->bHasRecord &&
      H0->Progress->Hero.Costume.BaseModel.IsEmpty()) {
    H0->Progress->Hero.Costume.BaseModel = TEXT("CoHModular");
    if (H0->Progress->Hero.Costume.ClassicParts.IsEmpty() && F.IsValid()) {
      if (const UCoHGameRules *R =
              F->GetGameInstance()->GetSubsystem<UCoHGameRules>()) {
        const FString Body = H0->Progress->Hero.Costume.CoHBody.IsEmpty()
                                 ? TEXT("male")
                                 : H0->Progress->Hero.Costume.CoHBody;
        R->PopulateDefaultClassicCostume(H0->Progress->Hero.Costume, Body);
      }
    }
    H0->RefreshBodyAndCostume();
  }
  NormalizeCostumeSubTab();
  if (!bCostumeCatalogLoaded) {
    bCostumeCatalogLoaded = true;
    IAssetRegistry &AR =
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
            TEXT("AssetRegistry"))
            .Get();
    auto ScanPresets = [&](const TCHAR *Path) {
      TArray<FAssetData> Found;
      AR.GetAssetsByPath(FName(Path), Found, true);
      for (const FAssetData &A : Found) {
        const FString N = A.AssetName.ToString();
        if (N.StartsWith(TEXT("SKM_")) && N.EndsWith(TEXT("_FaceMesh"))) {
          CachedFacePresets.AddUnique(N.Mid(4, N.Len() - 4 - 9));
        }
      }
    };
    ScanPresets(TEXT("/Game/Characters/MetaHumans/Heroes"));
    if (CachedFacePresets.IsEmpty()) {
      ScanPresets(TEXT("/Game/Characters/MetaHumans/Unpacked"));
    }
    CachedFacePresets.Sort();
    // Put MH_Hero_Male and MH_Hero_Female first, followed alphabetically by all
    // assembled MetaHuman faces (Ada, Aera, Bruce, Dominic, Grace, ...)!
    TArray<FString> OrderedFaces;
    if (CachedFacePresets.Contains(TEXT("MH_Hero_Male")))
      OrderedFaces.Add(TEXT("MH_Hero_Male"));
    if (CachedFacePresets.Contains(TEXT("MH_Hero_Female")))
      OrderedFaces.Add(TEXT("MH_Hero_Female"));
    for (const FString &P : CachedFacePresets) {
      OrderedFaces.AddUnique(P);
    }
    CachedFacePresets = MoveTemp(OrderedFaces);

    TArray<FAssetData> Assets;
    AR.GetAssetsByPath(FName(TEXT("/Game/CoH/HeroCreator/Gear")), Assets,
                       false);
    for (const FAssetData &A : Assets) {
      const FString AssetName = A.AssetName.ToString();
      if (AssetName.StartsWith(TEXT("SM_Gear_"))) {
        CachedGearIds.AddUnique(AssetName.Mid(8));
      }
    }
    TArray<FString> CustomFiles;
    FCoHCustomMeshLoader::ScanCustomGearFiles(CustomFiles);
    for (const FString &CF : CustomFiles) {
      CachedGearIds.AddUnique(TEXT("custom:") + CF);
    }
    CachedGearIds.Sort();

    TArray<FAssetData> BodyAssets;
    AR.GetAssetsByPath(FName(TEXT("/Game/CoH/HeroCreator/Bodies")), BodyAssets,
                       true);
    for (const FAssetData &A : BodyAssets) {
      if (A.AssetClassPath.GetAssetName() == FName(TEXT("SkeletalMesh"))) {
        CachedCustomBodies.AddUnique(A.AssetName.ToString());
      }
    }
    CachedCustomBodies.Sort();
  }

  if (CustomBodiesBox.IsValid()) {
    CustomBodiesBox->ClearChildren();
    if (CachedCustomBodies.Num() == 0) {
      CustomBodiesBox->AddSlot().AutoHeight()[HQ::Text(
          TEXT("No custom bodies imported yet (/Game/CoH/HeroCreator/Bodies)"),
          HQ::Body(12), HQ::Dim())];
    } else {
      TSharedRef<SUniformGridPanel> BGrid =
          SNew(SUniformGridPanel).SlotPadding(FMargin(3));
      for (int32 i = 0; i < CachedCustomBodies.Num(); ++i) {
        const FString BId = CachedCustomBodies[i];
        FString Label = BId;
        if (Label.StartsWith(TEXT("SKM_Body_"), ESearchCase::IgnoreCase))
          Label = Label.Mid(9);
        else if (Label.StartsWith(TEXT("SKM_"), ESearchCase::IgnoreCase))
          Label = Label.Mid(4);
        Label = Label.Replace(TEXT("_"), TEXT(" ")).ToUpper();
        BGrid->AddSlot(i % 2, i / 2)[HQ::Selectable(
            SNew(STextBlock)
                .Text(FText::FromString(Label))
                .Font(HQ::Label(10))
                .Justification(ETextJustify::Center),
            TAttribute<bool>::CreateLambda([this, BId] {
              const ACoHHeroCharacter *H = Hero();
              return H && H->Progress &&
                     H->Progress->Hero.Costume.BaseModel.Equals(
                         TEXT("CustomBody"), ESearchCase::IgnoreCase) &&
                     H->Progress->Hero.Costume.BodyType.Equals(
                         BId, ESearchCase::IgnoreCase);
            }),
            FOnClicked::CreateLambda([this, BId] {
              if (ACoHHeroCharacter *H = Hero();
                  H && H->Progress && H->Progress->bHasRecord) {
                H->Progress->Hero.Costume.bEnabled = true;
                H->Progress->Hero.Costume.BaseModel = TEXT("CustomBody");
                H->Progress->Hero.Costume.BodyType = BId;
                H->RefreshBodyAndCostume();
                bCostumeChanged = true;
              }
              return FReply::Handled();
            }),
            HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
            HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
            HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
      }
      CustomBodiesBox->AddSlot().AutoHeight()[BGrid];
    }
  }

  auto PopulateFacePresetBox = [&](TSharedPtr<SVerticalBox> TargetBox,
                                   int32 Cols) {
    if (!TargetBox.IsValid())
      return;
    TargetBox->ClearChildren();
    const TArray<FString> &Presets = CachedFacePresets;

    TSharedRef<SUniformGridPanel> PGrid =
        SNew(SUniformGridPanel).SlotPadding(FMargin(3));
    for (int32 i = 0; i < Presets.Num(); ++i) {
      const FString PId = Presets[i];
      FString Label = PId;
      if (Label.StartsWith(TEXT("MH_Hero_"), ESearchCase::IgnoreCase))
        Label = Label.Mid(8);
      else if (Label.StartsWith(TEXT("MH_"), ESearchCase::IgnoreCase))
        Label = Label.Mid(3);
      Label = Label.Replace(TEXT("_"), TEXT(" ")).ToUpper();
      PGrid->AddSlot(i % Cols, i / Cols)[HQ::Selectable(
          SNew(STextBlock)
              .Text(FText::FromString(Label))
              .Font(HQ::Label(10))
              .Justification(ETextJustify::Center),
          TAttribute<bool>::CreateLambda([this, PId] {
            const ACoHHeroCharacter *H = Hero();
            const FString Cur = (H && H->Progress)
                                    ? H->Progress->Hero.Costume.FacePreset
                                    : FString();
            const bool bUseDefault =
                Cur.IsEmpty() ||
                Cur.Equals(TEXT("MH_Hellion_Biker"), ESearchCase::IgnoreCase);
            return bUseDefault ? PId.Equals(TEXT("MH_Hero_Male"),
                                            ESearchCase::IgnoreCase)
                               : Cur.Equals(PId, ESearchCase::IgnoreCase);
          }),
          FOnClicked::CreateLambda([this, PId] {
            if (ACoHHeroCharacter *H = Hero();
                H && H->Progress && H->Progress->bHasRecord) {
              H->Progress->Hero.Costume.bEnabled = true;
              H->Progress->Hero.Costume.BaseModel = TEXT("MetaHuman");
              H->Progress->Hero.Costume.FacePreset = PId;
              H->RefreshBodyAndCostume();
              bCostumeChanged = true;
            }
            return FReply::Handled();
          }),
          HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
          HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
          HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(4, 6))];
    }
    if (Presets.Num() == 0) {
      TargetBox->AddSlot().AutoHeight()[HQ::Text(
          TEXT("Assemble MetaHumans into /Game/Characters/MetaHumans/Heroes to "
               "appear here"),
          HQ::Body(12), HQ::Dim())];
    } else {
      TargetBox->AddSlot().AutoHeight()[PGrid];
    }
  };
  PopulateFacePresetBox(CostumeFacePresetsBox, 3);
  PopulateFacePresetBox(FaceTabPresetsBox, 3);

  if (!CostumePieceRows.IsValid())
    return;
  CostumePieceRows->ClearChildren();

  auto GearSubCategory = [](const FString &Slot, const FString &Id) -> FString {
    const FString L = Id.ToLower();
    if (L.StartsWith(TEXT("custom:")))
      return TEXT("CUSTOM");
    if (Slot == TEXT("head")) {
      if (L.Contains(TEXT("gasmask")) || L.Contains(TEXT("half_mask")) ||
          L.Contains(TEXT("postapoc")) || L.Contains(TEXT("welding")))
        return TEXT("RESPIRATORS");
      if (L.Contains(TEXT("goggles")) || L.Contains(TEXT("visor")))
        return TEXT("GOGGLES & VISORS");
      if (L.Contains(TEXT("cowl")) || L.Contains(TEXT("mask")) ||
          L.Contains(TEXT("domino")) || L.Contains(TEXT("phantom")) ||
          L.Contains(TEXT("valkyrie")))
        return TEXT("MASKS & COWLS");
      return TEXT("HELMETS");
    }
    if (Slot == TEXT("back")) {
      if (L.Contains(TEXT("cape")))
        return TEXT("CAPES");
      if (L.Contains(TEXT("wing")))
        return TEXT("WINGS");
      return TEXT("PACKS & JETS");
    }
    if (Slot == TEXT("shoulders")) {
      if (L.Contains(TEXT("trellis")) || L.Contains(TEXT("tripo")))
        return TEXT("HD SCULPT");
      if (L.Contains(TEXT("cyborg")) || L.Contains(TEXT("clockwork")) ||
          L.Contains(TEXT("enforcer")))
        return TEXT("TECH & CYBORG");
      return TEXT("HEROIC & COH");
    }
    if (Slot == TEXT("chest")) {
      if (L.Contains(TEXT("trellis")) || L.Contains(TEXT("tripo")))
        return TEXT("HD ARMOR");
      if (L.Contains(TEXT("collar")) || L.Contains(TEXT("tie")))
        return TEXT("COLLARS");
      if (L.Contains(TEXT("harness")) || L.Contains(TEXT("vest")))
        return TEXT("HARNESS & VEST");
      return TEXT("PLATES & COH");
    }
    if (Slot == TEXT("belt")) {
      if (L.Contains(TEXT("trellis")) || L.Contains(TEXT("utility")) ||
          L.Contains(TEXT("tactical")) || L.Contains(TEXT("tech")))
        return TEXT("UTILITY & TECH");
      if (L.Contains(TEXT("mecha")) || L.Contains(TEXT("spikes")))
        return TEXT("ARMORED");
      return TEXT("HEROIC & COH");
    }
    if (Slot == TEXT("forearms")) {
      if (L.Contains(TEXT("gauntlet")) || L.Contains(TEXT("trellis")) ||
          L.Contains(TEXT("tripo")))
        return TEXT("GAUNTLETS");
      if (L.Contains(TEXT("claw")) || L.Contains(TEXT("cyborg")) ||
          L.Contains(TEXT("robot")) || L.Contains(TEXT("clockwork")))
        return TEXT("CYBER & CLAWS");
      return TEXT("BRACERS");
    }
    if (Slot == TEXT("boots")) {
      if (L.Contains(TEXT("trellis")) || L.Contains(TEXT("combat")) ||
          L.Contains(TEXT("exo")) || L.Contains(TEXT("tactical")))
        return TEXT("COMBAT & EXO");
      if (L.Contains(TEXT("mecha")))
        return TEXT("MECHA");
      return TEXT("CLASSIC COH");
    }
    if (Slot == TEXT("weapon")) {
      if (L.Contains(TEXT("sword")) || L.Contains(TEXT("katana")) ||
          L.Contains(TEXT("blade")) || L.Contains(TEXT("axe")) ||
          L.Contains(TEXT("dagger")) || L.Contains(TEXT("sai")))
        return TEXT("BLADES");
      if (L.Contains(TEXT("rifle")) || L.Contains(TEXT("pistol")) ||
          L.Contains(TEXT("gun")) || L.Contains(TEXT("blaster")) ||
          L.Contains(TEXT("carbine")))
        return TEXT("FIREARMS");
      return TEXT("SHIELDS & HEAVY");
    }
    if (Slot == TEXT("accessory")) {
      if (L.Contains(TEXT("drone")) || L.Contains(TEXT("scanner")) ||
          L.Contains(TEXT("holster")) || L.Contains(TEXT("medkit")) ||
          L.Contains(TEXT("tech")))
        return TEXT("TECH & TACTICAL");
      return TEXT("MYSTIC & FX");
    }
    return TEXT("GENERAL");
  };

  TArray<FString> SlotIds;
  TArray<FString> AvailableCats;
  AvailableCats.Add(TEXT("ALL"));
  bool bHasTintVariants = false;
  for (const FString &Id : CachedGearIds) {
    if (GearSlotForId(Id) != ActiveGearSlot)
      continue;
    SlotIds.Add(Id);
    AvailableCats.AddUnique(GearSubCategory(ActiveGearSlot, Id));
    if (Id.EndsWith(TEXT("_tint"), ESearchCase::IgnoreCase))
      bHasTintVariants = true;
  }
  if (!AvailableCats.Contains(ActiveGearCategory))
    ActiveGearCategory = TEXT("ALL");

  // Sort Tripo3D sculpts first, then TRELLIS/Hi3D fallbacks, then Classic CoH
  // alphabetically
  SlotIds.Sort([](const FString &A, const FString &B) {
    auto Rank = [](const FString &S) {
      const FString L = S.ToLower();
      if (L.StartsWith(TEXT("custom:")))
        return 0;
      if (L.Contains(TEXT("tripo")))
        return 1;
      if (L.Contains(TEXT("trellis")) || L.Contains(TEXT("hi3d")))
        return 2;
      return 3;
    };
    const int32 RA = Rank(A), RB = Rank(B);
    return RA != RB ? RA < RB : A < B;
  });

  // Sub-category filter bar (shown whenever slot has 2+ categories)
  if (AvailableCats.Num() > 2) {
    TSharedRef<SUniformGridPanel> CatGrid =
        SNew(SUniformGridPanel).SlotPadding(FMargin(2));
    const int32 CatCols = FMath::Min(AvailableCats.Num(), 3);
    for (int32 ci = 0; ci < AvailableCats.Num(); ++ci) {
      const FString CatName = AvailableCats[ci];
      CatGrid->AddSlot(ci % CatCols, ci / CatCols)[HQ::Selectable(
          SNew(STextBlock)
              .Text(FText::FromString(CatName))
              .Font(HQ::Label(9))
              .Justification(ETextJustify::Center),
          TAttribute<bool>::CreateLambda(
              [this, CatName] { return ActiveGearCategory == CatName; }),
          FOnClicked::CreateLambda([this, CatName] {
            ActiveGearCategory = CatName;
            RebuildCostume();
            return FReply::Handled();
          }),
          HQ::Box(HQ::C(0x16293d, .9f), HQ::Gold(.9f), 3.f, 1.f),
          HQ::Box(HQ::C(0x091120, .65f), HQ::Sky(.2f), 3.f, 1.f),
          HQ::Box(HQ::Blue(.2f), HQ::Sky(.45f), 3.f, 1.f), FMargin(4, 4))];
    }
    CostumePieceRows->AddSlot().AutoHeight().Padding(0, 0, 0, 5)[CatGrid];
  }

  // Optional PBR vs Tintable filter row (keeps list uncluttered!)
  if (bHasTintVariants) {
    static const TCHAR *FinModes[] = {TEXT("ALL"), TEXT("PBR"), TEXT("TINT")};
    TSharedRef<SHorizontalBox> FinRow = SNew(SHorizontalBox);
    for (int32 fi = 0; fi < 3; ++fi) {
      const FString FMode = FinModes[fi];
      FinRow->AddSlot().FillWidth(1).Padding(fi > 0 ? 2 : 0, 0, 0,
                                             0)[HQ::Selectable(
          SNew(STextBlock)
              .Text(FText::FromString(
                  fi == 0 ? TEXT("ALL FINISHES")
                          : (fi == 1 ? TEXT("HD PBR") : TEXT("TINTABLE"))))
              .Font(HQ::Label(9))
              .Justification(ETextJustify::Center),
          TAttribute<bool>::CreateLambda(
              [this, FMode] { return ActiveGearFinish == FMode; }),
          FOnClicked::CreateLambda([this, FMode] {
            ActiveGearFinish = FMode;
            RebuildCostume();
            return FReply::Handled();
          }),
          HQ::Box(HQ::C(0x16293d, .9f), HQ::Gold(.85f), 3.f, 1.f),
          HQ::Box(HQ::C(0x091120, .55f), HQ::Sky(.18f), 3.f, 1.f),
          HQ::Box(HQ::Blue(.18f), HQ::Sky(.4f), 3.f, 1.f), FMargin(4, 3))];
    }
    CostumePieceRows->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[FinRow];
  }

  TArray<FString> MatchingIds;
  for (const FString &Id : SlotIds) {
    if (ActiveGearCategory != TEXT("ALL") &&
        GearSubCategory(ActiveGearSlot, Id) != ActiveGearCategory)
      continue;
    const bool bIsTint = Id.EndsWith(TEXT("_tint"), ESearchCase::IgnoreCase);
    if (ActiveGearFinish == TEXT("PBR") && bIsTint)
      continue;
    if (ActiveGearFinish == TEXT("TINT") && !bIsTint)
      continue;
    MatchingIds.Add(Id);
  }

  TSharedRef<SUniformGridPanel> Grid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  auto AddCell = [&](int32 Idx, const FString &Id, const FString &Label) {
    Grid->AddSlot(Idx % 2, Idx / 2)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Label))
            .Font(HQ::Label(10))
            .Justification(ETextJustify::Center),
        TAttribute<bool>::CreateLambda([this, Id] {
          const ACoHHeroCharacter *H = Hero();
          if (!H || !H->Progress)
            return Id.IsEmpty();
          for (const FCoHGearSlot &G : H->Progress->Hero.Costume.Gear)
            if (G.Slot == ActiveGearSlot)
              return G.Id == Id;
          return Id.IsEmpty();
        }),
        FOnClicked::CreateLambda([this, Id] {
          EquipGearId(Id);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 7))];
  };

  AddCell(0, FString(), TEXT("NONE"));
  for (int32 i = 0; i < MatchingIds.Num(); ++i)
    AddCell(i + 1, MatchingIds[i], PrettyGearId(MatchingIds[i]));
  CostumePieceRows->AddSlot().AutoHeight()[Grid];

  if (ClassicGeosBox.IsValid() && ClassicPatternsBox.IsValid()) {
    ClassicGeosBox->ClearChildren();
    ClassicPatternsBox->ClearChildren();
    const UCoHGameRules *RulesPtr =
        F.IsValid() ? F->GetGameInstance()->GetSubsystem<UCoHGameRules>()
                    : nullptr;
    ACoHHeroCharacter *H = Hero();
    if (RulesPtr && H && H->Progress) {
      const FCoHCostume &Cos = H->Progress->Hero.Costume;
      const FString Body =
          Cos.CoHBody.IsEmpty() ? TEXT("male") : Cos.CoHBody.ToLower();
      if (const FCoHClassicBodyCatalog *BC =
              RulesPtr->ClassicCatalog().Bodies.Find(Body)) {
        const FCoHClassicSlotDef *SlotDef = nullptr;
        for (const FCoHClassicSlotDef &SD : BC->Slots) {
          if (SD.Name.Equals(ActiveClassicSlot, ESearchCase::IgnoreCase)) {
            SlotDef = &SD;
            break;
          }
        }
        if (SlotDef) {
          FString CurGeoId, CurPatId;
          for (const FCoHClassicPart &P : Cos.ClassicParts) {
            if (P.Slot.Equals(ActiveClassicSlot, ESearchCase::IgnoreCase)) {
              CurGeoId = P.GeoId;
              CurPatId = P.PatternId;
              break;
            }
          }

          TSharedRef<SUniformGridPanel> GGrid =
              SNew(SUniformGridPanel).SlotPadding(FMargin(2));
          int32 CellIdx = 0;
          auto AddGeoBtn = [&](const FString &GId, const FString &GName) {
            GGrid->AddSlot(CellIdx % 2, CellIdx / 2)[HQ::Selectable(
                SNew(STextBlock)
                    .Text(FText::FromString(GName.ToUpper()))
                    .Font(HQ::Label(10))
                    .Justification(ETextJustify::Center),
                TAttribute<bool>::CreateLambda([this, GId] {
                  const ACoHHeroCharacter *CurH = Hero();
                  if (!CurH || !CurH->Progress)
                    return GId.IsEmpty();
                  for (const FCoHClassicPart &P :
                       CurH->Progress->Hero.Costume.ClassicParts) {
                    if (P.Slot.Equals(ActiveClassicSlot,
                                      ESearchCase::IgnoreCase))
                      return P.GeoId.Equals(GId, ESearchCase::IgnoreCase);
                  }
                  return GId.IsEmpty() ||
                         GId.Equals(TEXT("None"), ESearchCase::IgnoreCase);
                }),
                FOnClicked::CreateLambda([this, GId, RulesPtr] {
                  ACoHHeroCharacter *CurH = Hero();
                  if (!CurH || !CurH->Progress || !CurH->Progress->bHasRecord)
                    return FReply::Handled();
                  FCoHCostume &MutCos = CurH->Progress->Hero.Costume;
                  MutCos.bEnabled = true;
                  FLinearColor C1 =
                      MutCos.PrimaryColor.A > 0.f
                          ? MutCos.PrimaryColor
                          : FLinearColor(0.15f, 0.35f, 0.85f, 1.f);
                  FLinearColor C2 =
                      MutCos.SecondaryColor.A > 0.f
                          ? MutCos.SecondaryColor
                          : FLinearColor(0.90f, 0.80f, 0.25f, 1.f);
                  for (const FCoHClassicPart &P : MutCos.ClassicParts) {
                    if (P.Slot.Equals(ActiveClassicSlot,
                                      ESearchCase::IgnoreCase)) {
                      C1 = P.Color1;
                      C2 = P.Color2;
                      break;
                    }
                  }
                  MutCos.ClassicParts.RemoveAll(
                      [this](const FCoHClassicPart &P) {
                        return P.Slot.Equals(ActiveClassicSlot,
                                             ESearchCase::IgnoreCase);
                      });
                  if (!GId.IsEmpty() &&
                      !GId.Equals(TEXT("None"), ESearchCase::IgnoreCase)) {
                    FCoHClassicPart NP;
                    NP.Slot = ActiveClassicSlot;
                    NP.GeoId = GId;
                    const FString BKey = MutCos.CoHBody.IsEmpty()
                                             ? TEXT("male")
                                             : MutCos.CoHBody.ToLower();
                    if (const FCoHClassicPatternDef *DefPat =
                            RulesPtr->FindClassicPattern(
                                BKey, ActiveClassicSlot, GId, FString())) {
                      NP.PatternId = DefPat->Id;
                    }
                    NP.Color1 = C1;
                    NP.Color2 = C2;
                    if (ActiveClassicSlot.Equals(TEXT("Head"),
                                                 ESearchCase::IgnoreCase)) {
                      FLinearColor Matched;
                      if (UCoHGameRules::TryGetMatchedSkinToneForHead(
                              NP.PatternId, NP.GeoId, Matched)) {
                        MutCos.SkinTone = Matched;
                      }
                    }
                    MutCos.ClassicParts.Add(MoveTemp(NP));
                  }
                  CurH->RebuildClassicModularParts();
                  CurH->ApplyCostumeAppearance();
                  RebuildCostume();
                  bCostumeChanged = true;
                  return FReply::Handled();
                }),
                HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
                HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
                HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f),
                FMargin(5, 6))];
            ++CellIdx;
          };

          if (SlotDef->bOptional)
            AddGeoBtn(TEXT("None"), TEXT("None"));
          const FCoHClassicGeoDef *SelectedGeo = nullptr;
          for (const FCoHClassicGeoDef &GD : SlotDef->Geos) {
            AddGeoBtn(GD.Id, GD.Name);
            if (GD.Id.Equals(CurGeoId, ESearchCase::IgnoreCase))
              SelectedGeo = &GD;
          }
          if (!SelectedGeo && !SlotDef->bOptional && SlotDef->Geos.Num() > 0)
            SelectedGeo = &SlotDef->Geos[0];
          ClassicGeosBox->AddSlot().AutoHeight()[GGrid];

          if (SelectedGeo) {
            TSharedRef<SUniformGridPanel> PGrid =
                SNew(SUniformGridPanel).SlotPadding(FMargin(2));
            for (int32 pi = 0; pi < SelectedGeo->Patterns.Num(); ++pi) {
              const FString PId = SelectedGeo->Patterns[pi].Id;
              const FString PName = SelectedGeo->Patterns[pi].Name;
              PGrid->AddSlot(pi % 2, pi / 2)[HQ::Selectable(
                  SNew(STextBlock)
                      .Text(FText::FromString(PName.ToUpper()))
                      .Font(HQ::Label(10))
                      .Justification(ETextJustify::Center),
                  TAttribute<bool>::CreateLambda([this, PId] {
                    const ACoHHeroCharacter *CurH = Hero();
                    if (!CurH || !CurH->Progress)
                      return false;
                    for (const FCoHClassicPart &P :
                         CurH->Progress->Hero.Costume.ClassicParts) {
                      if (P.Slot.Equals(ActiveClassicSlot,
                                        ESearchCase::IgnoreCase))
                        return P.PatternId.Equals(PId, ESearchCase::IgnoreCase);
                    }
                    return false;
                  }),
                  FOnClicked::CreateLambda([this, PId] {
                    ACoHHeroCharacter *CurH = Hero();
                    if (!CurH || !CurH->Progress || !CurH->Progress->bHasRecord)
                      return FReply::Handled();
                    for (FCoHClassicPart &P :
                         CurH->Progress->Hero.Costume.ClassicParts) {
                      if (P.Slot.Equals(ActiveClassicSlot,
                                        ESearchCase::IgnoreCase)) {
                        P.PatternId = PId;
                        if (ActiveClassicSlot.Equals(TEXT("Head"),
                                                     ESearchCase::IgnoreCase)) {
                          FLinearColor Matched;
                          if (UCoHGameRules::TryGetMatchedSkinToneForHead(
                                  P.PatternId, P.GeoId, Matched)) {
                            CurH->Progress->Hero.Costume.SkinTone = Matched;
                          }
                        }
                        break;
                      }
                    }
                    CurH->RebuildClassicModularParts();
                    CurH->ApplyCostumeAppearance();
                    bCostumeChanged = true;
                    return FReply::Handled();
                  }),
                  HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
                  HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
                  HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f),
                  FMargin(5, 6))];
            }
            ClassicPatternsBox->AddSlot().AutoHeight()[PGrid];
          }
        }
      }
    }
  }
}

// ---- powers
const FSlateBrush *SCoHTerminal::PowerIcon(FName Power) {
  if (const TSharedPtr<FSlateBrush> *Hit = IconBrushes.Find(Power))
    return Hit->Get();
  TSharedPtr<FSlateBrush> B;
  UCoHPowerDatabase *DB =
      F.IsValid() ? UCoHPowerDatabase::Get(F.Get()) : nullptr;
  const FCoHPowerDef *P = DB ? DB->FindPower(Power) : nullptr;
  if (UTexture2D *T = P && !P->Icon.IsEmpty() ? DB->Icon(P->Icon) : nullptr) {
    B = MakeShared<FSlateBrush>();
    B->SetResourceObject(T);
    B->ImageSize = FVector2D(40, 40);
  }
  IconBrushes.Add(Power, B);
  return B.Get();
}

void SCoHTerminal::SetEmitter(int32 Emitter) {
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Powers || SelectedPower.IsNone())
    return;
  FCoHPowerStyle &S = H->Powers->Styles.FindOrAdd(SelectedPower);
  S.Emitter = (ECoHEmitter)FMath::Clamp(Emitter, 0, 8);
  S.bCustomEmitter = true;
  bLooksChanged = true;
  if (ACoHHeroStage *St = F->Stage())
    St->PlayPower(SelectedPower);
}

void SCoHTerminal::SetTint(const FLinearColor &Tint) {
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Powers || SelectedPower.IsNone())
    return;
  H->Powers->Styles.FindOrAdd(SelectedPower).Tint = Tint;
  bLooksChanged = true;
  if (ACoHHeroStage *St = F->Stage())
    St->PlayPower(SelectedPower);
}

void SCoHTerminal::SetPowerClip(const FSoftObjectPath &Clip) {
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Powers || SelectedPower.IsNone())
    return;
  FCoHPowerStyle &S = H->Powers->Styles.FindOrAdd(SelectedPower);
  S.Clip = Clip;
  if (!Clip.IsValid())
    S.bMirror = false;
  bLooksChanged = true;
  if (ACoHHeroStage *St = F->Stage())
    St->PlayPower(SelectedPower);
}

void SCoHTerminal::TogglePowerMirror() {
  ACoHHeroCharacter *H = Hero();
  if (!H || !H->Powers || SelectedPower.IsNone())
    return;
  FCoHPowerStyle &S = H->Powers->Styles.FindOrAdd(SelectedPower);
  S.bMirror = !S.bMirror;
  bLooksChanged = true;
  if (ACoHHeroStage *St = F->Stage())
    St->PlayPower(SelectedPower);
}

void SCoHTerminal::RebuildPowerAnims() {
  if (!bPowerAnimsLoaded) {
    bPowerAnimsLoaded = true;
    IAssetRegistry &AR =
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>(
            TEXT("AssetRegistry"))
            .Get();
    TArray<FAssetData> Found;
    AR.GetAssetsByPath(FName(TEXT("/Game/CoH/Anims/Powers")), Found, true);
    for (const FAssetData &A : Found) {
      if (A.AssetClassPath.GetAssetName() != FName(TEXT("AnimSequence")))
        continue;
      const FString AssetName = A.AssetName.ToString();
      const FString PkgPath = A.PackagePath.ToString();
      if (PkgPath.Contains(TEXT("/_Source")) ||
          PkgPath.Contains(TEXT("/_Raw")) ||
          PkgPath.Contains(TEXT("/Powers/CoH")))
        continue;
      // Expected format: A_<NNN>_<CAT>_<CleanName>
      TArray<FString> Parts;
      AssetName.ParseIntoArray(Parts, TEXT("_"), false);
      FPowerAnimItem Item;
      Item.ObjectPath = A.GetObjectPathString();
      if (Parts.Num() >= 4 &&
          Parts[0].Equals(TEXT("A"), ESearchCase::IgnoreCase)) {
        Item.NumberTag = TEXT("#") + Parts[1];
        Item.Category = Parts[2].ToUpper();
        FString Pretty;
        for (int32 p = 3; p < Parts.Num(); ++p) {
          if (p > 3)
            Pretty += TEXT(" ");
          Pretty += Parts[p];
        }
        Item.Label = Pretty.ToUpper();
      } else {
        Item.NumberTag = TEXT("#---");
        Item.Category = TEXT("OTHER");
        Item.Label = AssetName.Replace(TEXT("_"), TEXT(" ")).ToUpper();
      }
      CachedPowerAnims.Add(MoveTemp(Item));
    }
    CachedPowerAnims.Sort([](const FPowerAnimItem &A, const FPowerAnimItem &B) {
      if (A.NumberTag != B.NumberTag)
        return A.NumberTag < B.NumberTag;
      return A.Label < B.Label;
    });
  }

  if (!PowerAnimsBox.IsValid())
    return;
  PowerAnimsBox->ClearChildren();

  TArray<const FPowerAnimItem *> Filtered;
  for (const FPowerAnimItem &It : CachedPowerAnims) {
    if (ActiveAnimCategory.Equals(TEXT("ALL"), ESearchCase::IgnoreCase) ||
        It.Category.Equals(ActiveAnimCategory, ESearchCase::IgnoreCase)) {
      Filtered.Add(&It);
    }
  }

  if (Filtered.Num() == 0) {
    PowerAnimsBox->AddSlot().AutoHeight()[HQ::Text(
        TEXT("No power animations imported under /Game/CoH/Anims/Powers"),
        HQ::Body(12), HQ::Dim())];
    return;
  }

  TSharedRef<SUniformGridPanel> Grid =
      SNew(SUniformGridPanel).SlotPadding(FMargin(2));
  for (int32 i = 0; i < Filtered.Num(); ++i) {
    const FPowerAnimItem It = *Filtered[i];
    const FString PathStr = It.ObjectPath;
    const FString Display =
        FString::Printf(TEXT("%s %s"), *It.NumberTag, *It.Label);
    const FString Tip = FString::Printf(TEXT("%s [%s] %s"), *It.NumberTag,
                                        *It.Category, *It.Label);
    Grid->AddSlot(
        i % 2,
        i / 2)[SNew(SBox).ToolTipText(FText::FromString(Tip))[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Display))
            .Font(HQ::Label(9))
            .AutoWrapText(true)
            .Justification(ETextJustify::Left)
            .ColorAndOpacity_Lambda([this, PathStr] {
              const ACoHHeroCharacter *H = Hero();
              const FCoHPowerStyle *S =
                  H && H->Powers ? H->Powers->Styles.Find(SelectedPower)
                                 : nullptr;
              const bool bSel =
                  S && S->Clip.IsValid() && S->Clip.ToString() == PathStr;
              return FSlateColor(bSel ? FLinearColor::White : HQ::Ink());
            }),
        TAttribute<bool>::CreateLambda([this, PathStr] {
          const ACoHHeroCharacter *H = Hero();
          const FCoHPowerStyle *S =
              H && H->Powers ? H->Powers->Styles.Find(SelectedPower) : nullptr;
          return S && S->Clip.IsValid() && S->Clip.ToString() == PathStr;
        }),
        FOnClicked::CreateLambda([this, PathStr] {
          SetPowerClip(FSoftObjectPath(PathStr));
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 4.f, 1.f), FMargin(6, 5))]];
  }
  PowerAnimsBox->AddSlot().AutoHeight()[Grid];
}

TSharedRef<SWidget> SCoHTerminal::MakePowers() {
  auto Def = [this]() -> const FCoHPowerDef * {
    UCoHPowerDatabase *DB =
        F.IsValid() ? UCoHPowerDatabase::Get(F.Get()) : nullptr;
    return DB && !SelectedPower.IsNone() ? DB->FindPower(SelectedPower)
                                         : nullptr;
  };

  TSharedRef<SUniformGridPanel> Deliveries =
      SNew(SUniformGridPanel).SlotPadding(FMargin(3));
  for (int32 i = 0; i < 9; ++i) {
    Deliveries->AddSlot(i % 3, i / 3)[HQ::Selectable(
        SNew(SBox).HAlign(HAlign_Center)[HQ::Text(
            EmitterNames[i], HQ::Label(11), HQ::C(0xcfe6ff))],
        TAttribute<bool>::CreateLambda([this, i] {
          const ACoHHeroCharacter *H = Hero();
          const FCoHPowerStyle *S =
              H && H->Powers ? H->Powers->Styles.Find(SelectedPower) : nullptr;
          return S && S->bCustomEmitter && (int32)S->Emitter == i;
        }),
        FOnClicked::CreateLambda([this, i] {
          SetEmitter(i);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Blue(), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1426, .6f), HQ::Sky(.2f), 4.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.5f), 4.f, 1.f), FMargin(6, 9))];
  }

  TSharedRef<SHorizontalBox> Colors = SNew(SHorizontalBox);
  for (const FSwatch &W : Swatches) {
    const FLinearColor Tint = W.Hex ? HQ::C(W.Hex) : FLinearColor(0, 0, 0, 0);
    const FLinearColor Shown = W.Hex ? HQ::C(W.Hex) : HQ::C(0x22324a);
    Colors->AddSlot().AutoWidth().Padding(
        0, 0, 8, 0)[SNew(SBox).WidthOverride(40).HeightOverride(40).ToolTipText(
        FText::FromString(W.Name))[HQ::Selectable(
        SNew(SBorder)
            .BorderImage(HQ::Box(Shown, HQ::Clear(), 14.f, 0.f))
            .Padding(0)[SNew(SBox)
                            .HAlign(HAlign_Center)
                            .VAlign(VAlign_Center)[HQ::Text(
                                W.Hex ? TEXT("") : TEXT("–"), HQ::Bold(14),
                                HQ::Muted())]],
        TAttribute<bool>::CreateLambda([this, Tint] {
          const ACoHHeroCharacter *H = Hero();
          const FCoHPowerStyle *S =
              H && H->Powers ? H->Powers->Styles.Find(SelectedPower) : nullptr;
          return S ? S->Tint.Equals(Tint, .01f) : Tint.A <= 0.f;
        }),
        FOnClicked::CreateLambda([this, Tint] {
          SetTint(Tint);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Clear(), FLinearColor::White, 20.f, 2.5f),
        HQ::Box(HQ::Clear(), HQ::Clear(), 20.f, 0.f),
        HQ::Box(HQ::Clear(), HQ::Sky(.6f), 20.f, 1.5f), FMargin(3))]];
  }

  static const TCHAR *AnimCats[] = {TEXT("ALL"),   TEXT("PUNCH"), TEXT("KICK"),
                                    TEXT("THROW"), TEXT("SWING"), TEXT("BLAST"),
                                    TEXT("GUN"),   TEXT("ACRO")};
  TSharedRef<SHorizontalBox> AnimCatBar = SNew(SHorizontalBox);
  for (int32 i = 0; i < UE_ARRAY_COUNT(AnimCats); ++i) {
    const FString Cat = AnimCats[i];
    AnimCatBar->AddSlot().FillWidth(1).Padding(
        i == 0 ? 0 : 2, 0, i == UE_ARRAY_COUNT(AnimCats) - 1 ? 0 : 2,
        0)[HQ::Selectable(
        SNew(STextBlock)
            .Text(FText::FromString(Cat))
            .Font(HQ::Label(9))
            .Justification(ETextJustify::Center)
            .ColorAndOpacity_Lambda([this, Cat] {
              return FSlateColor(
                  ActiveAnimCategory.Equals(Cat, ESearchCase::IgnoreCase)
                      ? FLinearColor::White
                      : HQ::Muted());
            }),
        TAttribute<bool>::CreateLambda([this, Cat] {
          return ActiveAnimCategory.Equals(Cat, ESearchCase::IgnoreCase);
        }),
        FOnClicked::CreateLambda([this, Cat] {
          ActiveAnimCategory = Cat;
          RebuildPowerAnims();
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.38f), HQ::Gold(.9f), 3.f, 1.f),
        HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.2f), 3.f, 1.f),
        HQ::Box(HQ::Blue(.16f), HQ::Sky(.45f), 3.f, 1.f), FMargin(3, 5))];
  }

  return SNew(SVerticalBox) +
         SVerticalBox::Slot().FillHeight(
             .42f)[SNew(SScrollBox) +
                   SScrollBox::Slot()[SAssignNew(PowerRows, SVerticalBox)]] +
         SVerticalBox::Slot().AutoHeight().Padding(0, 14, 0,
                                                   0)[SNew(SBox).HeightOverride(
             1)[SNew(SImage)
                    .Image(HQ::White())
                    .ColorAndOpacity(FSlateColor(HQ::Sky(.2f)))]] +
         SVerticalBox::Slot().FillHeight(.58f).Padding(0, 14, 0, 0)
             [SNew(SScrollBox) +
              SScrollBox::Slot()
                  [SNew(SVerticalBox) +
                   SVerticalBox::Slot().AutoHeight()
                       [SNew(SHorizontalBox) +
                        SHorizontalBox::Slot().FillWidth(1).VAlign(
                            VAlign_Center)[SNew(STextBlock)
                                               .Font(HQ::Title(26))
                                               .ColorAndOpacity(
                                                   FSlateColor(HQ::Ink()))
                                               .Text_Lambda([Def] {
                                                 const FCoHPowerDef *P = Def();
                                                 return FText::FromString(
                                                     P ? P->Display
                                                       : FString(TEXT(
                                                             "Pick a power")));
                                               })] +
                        SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                            [HQ::Button(TEXT("PLAY ON HERO"), HQ::EBtn::Primary,
                                        FOnClicked::CreateLambda([this] {
                                          if (ACoHHeroStage *St =
                                                  F.IsValid() ? F->Stage()
                                                              : nullptr)
                                            St->PlayPower(SelectedPower);
                                          return FReply::Handled();
                                        }),
                                        TAttribute<bool>::CreateLambda([this] {
                                          return !SelectedPower.IsNone() &&
                                                 Hero() != nullptr;
                                        }),
                                        13.f, 40.f)]] +
                   SVerticalBox::Slot().AutoHeight().Padding(
                       0, 6, 0,
                       0)[SNew(STextBlock)
                              .Font(HQ::Body(14))
                              .ColorAndOpacity(FSlateColor(HQ::Muted()))
                              .AutoWrapText(true)
                              .Text_Lambda([Def] {
                                const FCoHPowerDef *P = Def();
                                return FText::FromString(
                                    P ? (P->Help.IsEmpty() ? P->Short : P->Help)
                                      : FString());
                              })] +
                   SVerticalBox::Slot().AutoHeight().Padding(
                       0, 16, 0,
                       8)[HQ::Text(TEXT("DELIVERY (WHERE IT COMES FROM)"),
                                   HQ::Label(12), HQ::Sky())] +
                   SVerticalBox::Slot().AutoHeight()[Deliveries] +
                   SVerticalBox::Slot().AutoHeight().Padding(
                       0, 16, 0, 8)[HQ::Text(TEXT("ELEMENT COLOR"),
                                             HQ::Label(12), HQ::Sky())] +
                   SVerticalBox::Slot().AutoHeight()[Colors] +
                   SVerticalBox::Slot().AutoHeight().Padding(
                       0, 16, 0,
                       6)[SNew(SHorizontalBox) +
                          SHorizontalBox::Slot().FillWidth(1).VAlign(
                              VAlign_Center)[HQ::Text(
                              TEXT("POWER ANIMATION (ALL BODIES)"),
                              HQ::Label(12), HQ::Gold())] +
                          SHorizontalBox::Slot().AutoWidth().Padding(
                              0, 0, 6, 0)[HQ::Selectable(
                              SNew(STextBlock)
                                  .Font(HQ::Label(9))
                                  .Justification(ETextJustify::Center)
                                  .ColorAndOpacity_Lambda([this] {
                                    const ACoHHeroCharacter *H = Hero();
                                    const FCoHPowerStyle *S =
                                        H && H->Powers ? H->Powers->Styles.Find(
                                                             SelectedPower)
                                                       : nullptr;
                                    return FSlateColor((S && S->bMirror)
                                                           ? FLinearColor::White
                                                           : HQ::Ink());
                                  })
                                  .Text_Lambda([this] {
                                    const ACoHHeroCharacter *H = Hero();
                                    const FCoHPowerStyle *S =
                                        H && H->Powers ? H->Powers->Styles.Find(
                                                             SelectedPower)
                                                       : nullptr;
                                    return FText::FromString(
                                        (S && S->bMirror)
                                            ? TEXT("MIRROR L-R: ON")
                                            : TEXT("MIRROR L-R: OFF"));
                                  }),
                              TAttribute<bool>::CreateLambda([this] {
                                const ACoHHeroCharacter *H = Hero();
                                const FCoHPowerStyle *S =
                                    H && H->Powers
                                        ? H->Powers->Styles.Find(SelectedPower)
                                        : nullptr;
                                return S && S->bMirror;
                              }),
                              FOnClicked::CreateLambda([this] {
                                TogglePowerMirror();
                                return FReply::Handled();
                              }),
                              HQ::Box(HQ::Blue(.42f), HQ::Gold(), 4.f, 1.f),
                              HQ::Box(HQ::C(0x0a1324, .65f), HQ::Sky(.25f), 4.f,
                                      1.f),
                              HQ::Box(HQ::Blue(.16f), HQ::Sky(.5f), 4.f, 1.f),
                              FMargin(8, 4))] +
                          SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                              TEXT("DEFAULT"), HQ::EBtn::Secondary,
                              FOnClicked::CreateLambda([this] {
                                SetPowerClip(FSoftObjectPath());
                                return FReply::Handled();
                              }),
                              TAttribute<bool>::CreateLambda([this] {
                                const ACoHHeroCharacter *H = Hero();
                                const FCoHPowerStyle *S =
                                    H && H->Powers
                                        ? H->Powers->Styles.Find(SelectedPower)
                                        : nullptr;
                                return S && (S->Clip.IsValid() || S->bMirror);
                              }),
                              9.f, 24.f)]] +
                   SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
                       [SNew(STextBlock)
                            .Font(HQ::Body(11))
                            .ColorAndOpacity(FSlateColor(HQ::Muted()))
                            .AutoWrapText(true)
                            .Text_Lambda([this] {
                              const ACoHHeroCharacter *H = Hero();
                              const FCoHPowerStyle *S =
                                  H && H->Powers
                                      ? H->Powers->Styles.Find(SelectedPower)
                                      : nullptr;
                              if (!S || !S->Clip.IsValid())
                                return FText::FromString(FString::Printf(
                                    TEXT("Active clip: Default (click any "
                                         "#001-#%03d move to preview & attach, "
                                         "works on CoH & Custom bodies)"),
                                    CachedPowerAnims.Num()));
                              const FString PathStr = S->Clip.ToString();
                              const FString MirTag =
                                  S->bMirror ? TEXT(" [MIRRORED L<->R]")
                                             : TEXT("");
                              for (const FPowerAnimItem &It :
                                   CachedPowerAnims) {
                                if (It.ObjectPath == PathStr) {
                                  return FText::FromString(FString::Printf(
                                      TEXT("Active clip: %s [%s] %s%s"),
                                      *It.NumberTag, *It.Category, *It.Label,
                                      *MirTag));
                                }
                              }
                              return FText::FromString(TEXT("Active clip: ") +
                                                       S->Clip.GetAssetName() +
                                                       MirTag);
                            })] +
                   SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0,
                                                             6)[AnimCatBar] +
                   SVerticalBox::Slot()
                       .AutoHeight()[SNew(SBox).MaxDesiredHeight(
                           220)[SNew(SScrollBox) +
                                SScrollBox::Slot()[SAssignNew(PowerAnimsBox,
                                                              SVerticalBox)]]] +
                   SVerticalBox::Slot().AutoHeight().Padding(0, 18, 0, 0)
                       [SNew(SHorizontalBox) +
                        SHorizontalBox::Slot().AutoWidth()[HQ::Button(
                            TEXT("SAVE TO HERO FILE"), HQ::EBtn::Secondary,
                            FOnClicked::CreateLambda([this] {
                              if (F.IsValid())
                                F->SaveStageLooks();
                              bLooksChanged = false;
                              return FReply::Handled();
                            }),
                            TAttribute<bool>::CreateLambda(
                                [this] { return bLooksChanged; }),
                            13.f, 40.f)] +
                        SHorizontalBox::Slot()
                            .FillWidth(1)
                            .VAlign(VAlign_Center)
                            .Padding(14, 0, 0, 0)
                                [SNew(STextBlock)
                                     .Font(HQ::Body(13))
                                     .ColorAndOpacity(FSlateColor(HQ::Dim()))
                                     .AutoWrapText(true)
                                     .Text_Lambda([this] {
                                       return FText::FromString(
                                           bLooksChanged
                                               ? TEXT("Unsaved changes (Call "
                                                      "also saves them)")
                                               : TEXT("Looks save to this PC"));
                                     })]]]];
}

void SCoHTerminal::RebuildPowers() {
  if (!PowerRows.IsValid())
    return;
  PowerRows->ClearChildren();
  const ACoHHeroCharacter *H = Hero();
  UCoHPowerDatabase *DB =
      F.IsValid() ? UCoHPowerDatabase::Get(F.Get()) : nullptr;
  if (!H || !H->Progress || !H->Progress->bHasRecord || !DB) {
    PowerRows->AddSlot()
        .AutoHeight()[SNew(STextBlock)
                          .Font(HQ::Body(15))
                          .ColorAndOpacity(FSlateColor(HQ::Muted()))
                          .AutoWrapText(true)
                          .Text(FText::FromString(
                              TEXT("The hero's powers show once the hero file "
                                   "and the game rules are loaded.")))];
    return;
  }
  // the powers the hero picked, in pick order
  TArray<FName> List;
  for (const FCoHHeroPick &P : H->Progress->Hero.Picks)
    if (DB->FindPower(P.Power))
      List.AddUnique(P.Power);
  if (!List.Contains(SelectedPower))
    SelectedPower = List.Num() ? List[0] : NAME_None;
  for (const FName &Id : List) {
    const FCoHPowerDef *P = DB->FindPower(Id);
    const FSlateBrush *Icon = PowerIcon(Id);
    PowerRows->AddSlot().AutoHeight().Padding(0, 0, 0, 4)[HQ::Selectable(
        SNew(SHorizontalBox) +
            SHorizontalBox::Slot()
                .AutoWidth()
                .VAlign(VAlign_Center)
                .Padding(0, 0, 12,
                         0)[SNew(SBox).WidthOverride(34).HeightOverride(
                    34)[Icon ? StaticCastSharedRef<SWidget>(
                                   SNew(SImage).Image(Icon))
                             : StaticCastSharedRef<SWidget>(
                                   SNew(SBorder).BorderImage(
                                       HQ::Box(HQ::Blue(.25f), HQ::Sky(.4f),
                                               17.f, 1.f)))]] +
            SHorizontalBox::Slot().FillWidth(1).VAlign(
                VAlign_Center)[HQ::Text(P->Display, HQ::Bold(16), HQ::Ink())] +
            SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[HQ::Text(
                PrettySet(P->SetId), HQ::Body(13), HQ::Dim())],
        TAttribute<bool>::CreateLambda(
            [this, Id] { return SelectedPower == Id; }),
        FOnClicked::CreateLambda([this, Id] {
          SelectedPower = Id;
          if (ACoHHeroStage *St = F.IsValid() ? F->Stage() : nullptr)
            St->PlayPower(Id);
          return FReply::Handled();
        }),
        HQ::Box(HQ::Blue(.3f), HQ::Blue(), 4.f, 1.f),
        HQ::Box(HQ::C(0x0a1426, .5f), HQ::Clear(), 4.f, 0.f),
        HQ::Box(HQ::Blue(.14f), HQ::Sky(.35f), 4.f, 1.f), FMargin(10, 6))];
  }
  RebuildPowerAnims();
}

// ---- nemesis file
void SCoHTerminal::RebuildNemesis() {
  if (!NemesisBox.IsValid() || !F.IsValid())
    return;
  NemesisBox->ClearChildren();
  const FString File = F->ChosenHero().IsEmpty() ? FString() : F->ChosenHero();
  const TArray<FCoHRivalCard> Rivals = F->Rivals(File);
  if (Rivals.Num() == 0) {
    NemesisBox->AddSlot()
        .AutoHeight()[HQ::Text(TEXT("NEMESIS FILE"), HQ::Label(12), HQ::Sky())];
    NemesisBox->AddSlot().AutoHeight().Padding(
        0, 10, 0,
        0)[HQ::Text(TEXT("No rivals on file"), HQ::Title(28), HQ::Ink())];
    NemesisBox->AddSlot().AutoHeight().Padding(
        0, 10, 0, 0)[SNew(STextBlock)
                         .Font(HQ::Body(15))
                         .ColorAndOpacity(FSlateColor(HQ::Muted()))
                         .AutoWrapText(true)
                         .Text(FText::FromString(TEXT(
                             "When a villain defeats you, Freedom Corps opens "
                             "a Rival File on them here. In future clashes, "
                             "flagged Rivals attempt interruptible escapes "
                             "and climb from Marked to Supervillain until "
                             "you end their story in a Nemesis Showdown.")))];
    return;
  }

  const FCoHRivalCard &N = Rivals[0];
  TSharedRef<SHorizontalBox> Track = SNew(SHorizontalBox);
  for (int32 s = 0; s <= 5; ++s) {
    const bool bReached = s <= N.Stage;
    Track->AddSlot().FillWidth(1).Padding(0, 0, s < 5 ? 4 : 0, 0)
        [SNew(SVerticalBox) +
         SVerticalBox::Slot().AutoHeight()[SNew(SBox).HeightOverride(
             6)[SNew(SBorder).BorderImage(HQ::Box(
             bReached ? HQ::Red() : HQ::C(0x1a2840), HQ::Clear(), 3.f, 0.f))]] +
         SVerticalBox::Slot().AutoHeight().Padding(
             0, 6, 0, 0)[SNew(STextBlock)
                             .Font(HQ::Label(9))
                             .ColorAndOpacity(FSlateColor(
                                 s == N.Stage ? HQ::Red() : HQ::Dim()))
                             .AutoWrapText(true)
                             .Text(FText::FromString(
                                 FCoHRivalCard::StageName(s).ToUpper()))]];
  }

  FString Sub = N.Faction;
  if (!N.Rank.IsEmpty())
    Sub += TEXT("  |  ") + N.Rank;
  Sub += FString::Printf(TEXT("  |  Level %d"), N.Level);
  NemesisBox->AddSlot().AutoHeight()[HQ::Text(N.bNemesis ? TEXT("NEMESIS FILE")
                                                         : TEXT("RIVAL FILE"),
                                              HQ::Label(12), HQ::Red())];
  NemesisBox->AddSlot().AutoHeight().Padding(
      0, 8, 0, 0)[HQ::Text(N.Name, HQ::Title(36), HQ::Ink())];
  NemesisBox->AddSlot().AutoHeight().Padding(
      0, 2, 0, 0)[HQ::Text(Sub, HQ::Body(15), HQ::Muted())];
  NemesisBox->AddSlot().AutoHeight().Padding(
      0, 20, 0, 8)[HQ::Text(TEXT("RISE TO POWER"), HQ::Label(12), HQ::Sky())];
  NemesisBox->AddSlot().AutoHeight()[Track];
  NemesisBox->AddSlot().AutoHeight().Padding(0, 18, 0, 0)[HQ::Text(
      FString::Printf(TEXT("Grudge %d / 10   |   %d arrest%s   |   %s"),
                      N.Grudge, N.Arrests,
                      N.Arrests == 1 ? TEXT("") : TEXT("s"),
                      N.Status.IsEmpty() ? TEXT("at large") : *N.Status),
      HQ::Bold(15), HQ::Ink())];
  if (N.Stage >= 4 && !N.Status.Contains(TEXT("forever"), ESearchCase::IgnoreCase) && !N.Status.Contains(TEXT("Zigursky"), ESearchCase::IgnoreCase)) {
    NemesisBox->AddSlot().AutoHeight().Padding(0, 12, 0, 0)[SNew(SBorder)
        .BorderImage(HQ::Box(HQ::C(0x3a0f18), HQ::Red(), 6.f, 1.f))
        .Padding(FMargin(14.f, 10.f))[HQ::Text(
            TEXT("ACTIVE SHOWDOWN LAIR: Enter Paragon City and look for the glowing Crimson Nemesis Lair Door (press E) to finish them forever!"),
            HQ::Bold(13), HQ::C(0xffd2a8))]];
  }
  if (N.History.Num()) {
    NemesisBox->AddSlot().AutoHeight().Padding(
        0, 20, 0, 8)[HQ::Text(TEXT("ENCOUNTERS"), HQ::Label(12), HQ::Sky())];
    for (int32 i = 0; i < FMath::Min(8, N.History.Num()); ++i)
      NemesisBox->AddSlot().AutoHeight().Padding(
          0, 2)[HQ::Text(N.History[i], HQ::Body(14), HQ::Muted())];
  }
  if (Rivals.Num() > 1) {
    FString Others;
    for (int32 i = 1; i < Rivals.Num(); ++i)
      Others += (i > 1 ? TEXT(", ") : TEXT("")) +
                FString::Printf(TEXT("%s (%s, %s)"), *Rivals[i].Name,
                                *Rivals[i].Faction,
                                *FCoHRivalCard::StageName(Rivals[i].Stage));
    NemesisBox->AddSlot().AutoHeight().Padding(
        0, 20, 0,
        0)[SNew(STextBlock)
               .Font(HQ::Body(14))
               .ColorAndOpacity(FSlateColor(HQ::C(0xffb0b0)))
               .AutoWrapText(true)
               .Text(FText::FromString(TEXT("Also watching you: ") + Others))];
  }
}

// ---- database
void SCoHTerminal::RebuildDatabase() {
  if (!DatabaseBox.IsValid() || !F.IsValid())
    return;
  DatabaseBox->ClearChildren();
  FString Category;
  for (const FCoHDatabaseEntry &E : F->Database) {
    if (E.Category != Category) {
      Category = E.Category;
      DatabaseBox->AddSlot().AutoHeight().Padding(
          0, DatabaseBox->NumSlots() ? 18 : 0, 0,
          8)[HQ::Text(Category.ToUpper(), HQ::Label(12), HQ::Sky())];
    }
    DatabaseBox->AddSlot().AutoHeight().Padding(
        0, 0, 0,
        8)[SNew(SBorder)
               .BorderImage(
                   HQ::Box(HQ::C(0x0a1426, .6f), HQ::Sky(.18f), 4.f, 1.f))
               .Padding(FMargin(
                   14,
                   10))[SNew(SVerticalBox) +
                        SVerticalBox::Slot().AutoHeight()[HQ::Text(
                            E.Title, HQ::Bold(16), HQ::Ink())] +
                        SVerticalBox::Slot().AutoHeight().Padding(
                            0, 4, 0,
                            0)[SNew(STextBlock)
                                   .Font(HQ::Body(14))
                                   .ColorAndOpacity(FSlateColor(HQ::Muted()))
                                   .AutoWrapText(true)
                                   .Text(FText::FromString(E.Body))]]];
  }
  if (F->Database.Num() == 0)
    DatabaseBox->AddSlot().AutoHeight()[HQ::Text(
        TEXT("No entries (DefaultGame.ini, CoHFrontend Database)"),
        HQ::Body(15), HQ::Muted())];
}

// =================================================================== rebuild
void SCoHTerminal::Rebuild() {
  if (!F.IsValid())
    return;
  BuiltRevision = F->HeroesRevision();
  BuiltHero = Hero();

  if (RosterRows.IsValid()) {
    RosterRows->ClearChildren();
    auto Row = [this](const FString &File, const FString &Name,
                      const FString &Class, const FString &Line) {
      const FLinearColor Col = HQ::ArchetypeColor(Class);
      RosterRows->AddSlot().AutoHeight().Padding(0, 0, 0, 6)[HQ::Selectable(
          SNew(SHorizontalBox) +
              SHorizontalBox::Slot()
                  .AutoWidth()
                  .VAlign(VAlign_Center)
                  .Padding(0, 0, 12,
                           0)[SNew(SBox).WidthOverride(44).HeightOverride(
                      44)[SNew(SBorder)
                              .BorderImage(HQ::Box(Col, HQ::Clear(), 22.f, 0.f))
                              .HAlign(HAlign_Center)
                              .VAlign(VAlign_Center)[HQ::Text(
                                  Name.Left(1).ToUpper(), HQ::Title(22),
                                  HQ::C(0x10080a))]]] +
              SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                  [SNew(SVerticalBox) +
                   SVerticalBox::Slot()
                       .AutoHeight()[HQ::Text(Name, HQ::Bold(17), HQ::Ink())] +
                   SVerticalBox::Slot().AutoHeight().Padding(
                       0, 2, 0, 0)[HQ::Text(Line, HQ::Body(13), HQ::Muted())]],
          TAttribute<bool>::CreateLambda(
              [this, File] { return F.IsValid() && F->ChosenHero() == File; }),
          FOnClicked::CreateLambda([this, File] {
            if (!F.IsValid() || F->ChosenHero() == File)
              return FReply::Handled();
            // unsaved looks and costume edits stay with the hero they were made
            // on
            if (bLooksChanged) {
              F->SaveStageLooks();
              bLooksChanged = false;
            }
            if (bCostumeChanged) {
              F->SaveStageCostume();
              bCostumeChanged = false;
            }
            F->ChooseHero(File);
            return FReply::Handled();
          }),
          HQ::Box(HQ::Blue(.28f), HQ::Gold(.9f), 6.f, 1.5f),
          HQ::Box(HQ::C(0x0a1426, .55f), HQ::Sky(.15f), 6.f, 1.f),
          HQ::Box(HQ::Blue(.14f), HQ::Sky(.45f), 6.f, 1.f), FMargin(10, 8))];
    };
    for (const FCoHHeroCard &C : F->Heroes())
      Row(C.File, C.Name, C.Class,
          FString::Printf(TEXT("Level %d %s"), C.Level, *C.ArchetypeName()) +
              (C.Origin.IsEmpty() ? FString() : TEXT(" | ") + C.Origin));
    Row(FString(), TEXT("Starter hero"), TEXT("Class_Blaster"),
        TEXT("The test hero from the rules data"));
  }
  RebuildCostume();
  RebuildPowers();
  RebuildNemesis();
  RebuildDatabase();
}
