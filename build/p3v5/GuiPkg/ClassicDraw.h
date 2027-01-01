// Native GOP blitter for the supplied classic frame. The frame strips use BGR24.
typedef struct {
  UINT16 Offset;
  INT8 Left, Top;
  UINT8 W, H, Advance;
} CLASSIC_GLYPH;
#include "ClassicAssets.h"

#define CLASSIC_WHITE  0xF8F8F8U
#define CLASSIC_GREY   0x9F9F9FU
#define CLASSIC_GOLD   0xFFDD00U

STATIC VOID
ClassicPixel (INT32 X, INT32 Y, UINT32 Rgb, UINT32 A)
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL *P;
  if ((UINT32)X >= gFb.Width || (UINT32)Y >= gFb.Height || A == 0) return;
  P = gFb.BackBuf + Y * 1024 + X;
  P->Blue  = (UINT8)((P->Blue  * (255 - A) + (Rgb & 255) * A) / 255);
  P->Green = (UINT8)((P->Green * (255 - A) + ((Rgb >> 8) & 255) * A) / 255);
  P->Red   = (UINT8)((P->Red   * (255 - A) + ((Rgb >> 16) & 255) * A) / 255);
}

STATIC VOID
ClassicType (INT32 X, INT32 Y, INT32 End, CONST CHAR8 *Text, UINT32 Color, BOOLEAN Big)
{
  while (Text && *Text) {
    UINT8 C = (UINT8)*Text++;
    CONST CLASSIC_GLYPH *G;
    CONST UINT8 *Mask;
    if (C < 32 || C > 126) C = '?';
    if (Big && (C < '0' || C > ':')) continue;
    G = Big ? &mMetrics28[C-'0'] : &mMetrics15[C-32];
    Mask = (Big ? mGlyphs28 : mGlyphs15) + G->Offset;
    if (X + G->Advance > End) break;
    for (INT32 J = 0; J < G->H; J++) {
      for (INT32 I = 0; I < G->W; I++) {
        ClassicPixel (X+G->Left+I, Y+G->Top+J, Color, *Mask++);
      }
    }
    X += G->Advance - (Big ? 1 : 0);
  }
}

STATIC VOID
ClassicText (INT32 X, INT32 Y, INT32 End, CONST CHAR8 *Text, UINT32 Color)
{
  ClassicType (X, Y, End, Text, Color, FALSE);
}

STATIC VOID
ClassicBlit (INT32 X, INT32 Y, INT32 W, INT32 H, INT32 Pitch, CONST UINT8 *Src)
{
  for (INT32 J = 0; J < H; J++) {
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL *Dst = gFb.BackBuf + (Y+J)*1024 + X;
    CONST UINT8 *S = Src + J*Pitch*3;
    for (INT32 I = 0; I < W; I++, S+=3) {
      Dst[I].Blue = S[0];
      Dst[I].Green = S[1];
      Dst[I].Red = S[2];
      Dst[I].Reserved = 0;
    }
  }
}

STATIC VOID
ClassicClock (VOID)
{
  EFI_TIME T;
  CHAR8 S[32];
  STATIC CONST CHAR8 *Days[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
  STATIC CONST UINT32 Bias[] = {0,3,2,5,0,3,5,1,4,6,2,4};
  UINT32 Year;
  // Interpolate the red background between the clear bands above/below the old clock.
  for (INT32 Y = 31; Y <= 65; Y++) {
    for (INT32 X = 837; X <= 1012; X++) {
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL *P = gFb.BackBuf + Y*1024 + X;
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL A = gFb.BackBuf[30*1024+X];
      EFI_GRAPHICS_OUTPUT_BLT_PIXEL B = gFb.BackBuf[66*1024+X];
      P->Red   = (UINT8)((A.Red*(66-Y)+B.Red*(Y-30))/36);
      P->Green = (UINT8)((A.Green*(66-Y)+B.Green*(Y-30))/36);
      P->Blue  = (UINT8)((A.Blue*(66-Y)+B.Blue*(Y-30))/36);
    }
  }
  if (EFI_ERROR (gRT->GetTime (&T, NULL)) || T.Month < 1 || T.Month > 12 || T.Year < 1900) return;
  Year = T.Year - (T.Month < 3 ? 1U : 0U);
  AsciiSPrint (S, sizeof (S), "%02u/%02u/%04u", (UINT32)T.Month, (UINT32)T.Day, (UINT32)T.Year);
  INT32 DateX = 840;
  for (UINTN I = 0; S[I]; I++) {
    CHAR8 Letter[] = {S[I], 0};
    ClassicText (DateX, 29, DateX+16, Letter, CLASSIC_WHITE);
    DateX += S[I] == '/' ? 6 : 9;
  }
  ClassicText (840, 47, 936, Days[(Year+Year/4-Year/100+Year/400+Bias[T.Month-1]+T.Day)%7], CLASSIC_WHITE);
  AsciiSPrint (S, sizeof (S), "%02u:%02u", (UINT32)T.Hour, (UINT32)T.Minute);
  ClassicType (929, 31, 1020, S, CLASSIC_WHITE, TRUE);
}

STATIC VOID
ClassicBrand (VOID)
{
  STATIC CONST CHAR8 Title[] = "Blasted Bios";
  INT32 Width = 0;
  for (UINTN I = 0; Title[I]; I++) Width += mMetrics20[Title[I]-32].Advance + 1;
  INT32 X = (1024-Width)/2;
  for (UINTN I = 0; Title[I]; I++) {
    CONST CLASSIC_GLYPH *G = &mMetrics20[Title[I]-32];
    CONST UINT8 *Mask = mGlyphs20 + G->Offset;
    for (INT32 Row = 0; Row < G->H; Row++) {
      UINT32 Light = Row < 7 ? 255 - Row * 7 : MIN (250, 178 + (Row-7)*9);
      for (INT32 Col = 0; Col < G->W; Col++) {
        ClassicPixel (X+G->Left+Col, Row+G->Top-1, Light * 0x010101U, *Mask++);
      }
    }
    X += G->Advance + 1;
  }
}

STATIC VOID
ClassicFrame (UINTN Active)
{
  STATIC CONST INT32 Bars[] = {69,173,277,381,485,589,693};
  ClassicBlit (0, 0, 1024, 150, 1024, mHeader);
  ClassicBrand ();
  ClassicBlit (0, 150, 64, 544, 64, mLeftEdge);
  // Submenu bullets are drawn for the current rows only.
  ClassicBlit (56, 332, 8, 10, 64, mLeftEdge + (158*64+56)*3);
  ClassicBlit (936, 150, 88, 544, 88, mRightEdge);
  ClassicBlit (0, 694, 1024, 74, 1024, mFooter);
  for (INT32 Y = 150; Y < 694; Y+=24) {
    for (INT32 X = 64; X < 936; X+=24) {
      ClassicBlit (X, Y, MIN (24, 936-X), MIN (24, 694-Y), 24, mWeave);
    }
  }
  ZeroMem (gTabRects, sizeof (gTabRects));
  for (UINTN I = 0; I < ARRAY_SIZE (Bars); I++) {
    gTabRects[mNav[I]] = (T5810_RECT){Bars[I]-6, 68, 103, 34};
    if (Active != 0 && (I == 0 || I == Active)) {
      for (INT32 Y = 77; Y < 90; Y++) {
        for (INT32 X = Bars[I]; X < Bars[I]+90; X++) {
          EFI_GRAPHICS_OUTPUT_BLT_PIXEL *P = &gFb.BackBuf[Y*1024+X];
          if (P->Green > 15 && P->Red > 65) {
            P->Green = (UINT8)MIN (255, (UINT32)P->Green * (I == 0 ? 67 : 149) / 100);
          }
        }
      }
    }
  }
  if (Active != 0 && Active < ARRAY_SIZE (Bars)) {
    ClassicBlit (62, 92, 103, 16, 1024, mHeader + (92*1024+166)*3);
    ClassicBlit (Bars[Active]-7, 92, 103, 16, 1024, mHeader + (92*1024+62)*3);
  }
  ClassicClock ();
}

STATIC VOID
ClassicHighlight (INT32 Y)
{
  for (INT32 J = 0; J < 22; J++) {
    INT32 Edge = ABS (J-11)/2;
    for (INT32 X = 64+Edge; X < 742-Edge; X++) {
      if ((X*2-J+24)%12 < 6) ClassicPixel (X,Y+J,0x600E00,255);
    }
  }
}

STATIC VOID
ClassicRow (INT32 Y, CONST CHAR8 *Name, CONST CHAR8 *Value, CONST CHAR8 *Extra,
            BOOLEAN Selected, BOOLEAN Dim, BOOLEAN Submenu)
{
  UINT32 Color = Selected ? CLASSIC_GOLD : (Dim ? CLASSIC_GREY : CLASSIC_WHITE);
  if (Selected) ClassicHighlight (Y);
  if (Submenu) {
    FbFillRect (&gFb, 56, Y+6, 8, 8, 0x9C0017);
    FbHLine (&gFb, 56, Y+6, 8, 0xDE0039);
  }
  ClassicText (72, Y-2, 542, Name, Color);
  ClassicText (552, Y-2, Extra && Extra[0] ? 660 : 926, Value, Color);
  ClassicText (664, Y-2, 928, Extra, Color);
}
