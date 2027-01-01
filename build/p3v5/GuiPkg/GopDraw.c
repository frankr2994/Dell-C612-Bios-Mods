/** @file
  Double-buffered GOP immediate-mode 2D renderer and 8x16 bitmap text engine
  for T5810Gui.efi. Zero external font/image dependencies.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include "GuiInternal.h"
#include "Font8x16.h"

STATIC
EFI_GRAPHICS_OUTPUT_BLT_PIXEL
MakePixel (
  IN UINT32  Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Px;

  Px.Red      = (UINT8)((Rgb >> 16) & 0xFFU);
  Px.Green    = (UINT8)((Rgb >> 8) & 0xFFU);
  Px.Blue     = (UINT8)(Rgb & 0xFFU);
  Px.Reserved = 0;
  return Px;
}

EFI_STATUS
FbInit (
  OUT T5810_FB  *Fb
  )
{
  EFI_STATUS                            Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL          *Gop;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION  *Info;
  UINTN                                 InfoSize;
  UINT32                                Mode;
  UINT32                                Best1280 = MAX_UINT32;
  UINT32                                Best1024 = MAX_UINT32;
  UINT32                                BestOther = MAX_UINT32;
  UINT32                                BestOtherArea = 0;
  UINT32                                TargetMode;

  if (Fb == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  ZeroMem (Fb, sizeof (*Fb));

  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (EFI_ERROR (Status) || Gop == NULL || Gop->Mode == NULL) {
    return EFI_UNSUPPORTED;
  }

  // The board's classic interface uses the native 1024x768 GOP mode.
  for (Mode = 0; Mode < Gop->Mode->MaxMode; Mode++) {
    Info     = NULL;
    InfoSize = 0;
    if (EFI_ERROR (Gop->QueryMode (Gop, Mode, &InfoSize, &Info)) || Info == NULL) {
      continue;
    }
    if (Info->PixelFormat != PixelBltOnly) {
      UINT32  W = Info->HorizontalResolution;
      UINT32  H = Info->VerticalResolution;
      if (W == 1280U && H == 720U && Best1280 == MAX_UINT32) {
        Best1280 = Mode;
      } else if (W == 1024U && H == 768U && Best1024 == MAX_UINT32) {
        Best1024 = Mode;
      } else if (W >= 800U && H >= 600U && W <= 1920U && H <= 1200U) {
        UINT32  Area = W * H;
        if (Area > BestOtherArea && Area <= (1280U * 1024U)) {
          BestOtherArea = Area;
          BestOther     = Mode;
        }
      }
    }
    FreePool (Info);
  }

  Fb->OrigModeIndex = Gop->Mode->Mode;
  Fb->ModeChanged   = FALSE;
  TargetMode        = Gop->Mode->Mode;
  if (Best1024 != MAX_UINT32) {
    TargetMode = Best1024;
  } else if (Best1280 != MAX_UINT32) {
    TargetMode = Best1280;
  } else if (BestOther != MAX_UINT32 &&
             (Gop->Mode->Info->HorizontalResolution < 800U || Gop->Mode->Info->VerticalResolution < 600U))
  {
    TargetMode = BestOther;
  }

  if (TargetMode != Gop->Mode->Mode) {
    if (!EFI_ERROR (Gop->SetMode (Gop, TargetMode))) {
      Fb->ModeChanged = TRUE;
    }
  }

  Fb->Gop       = Gop;
  Fb->Width     = Gop->Mode->Info->HorizontalResolution;
  Fb->Height    = Gop->Mode->Info->VerticalResolution;
  Fb->ModeIndex = Gop->Mode->Mode;

  if (Fb->Width == 0 || Fb->Height == 0 || Fb->Width > 4096U || Fb->Height > 2160U) {
    return EFI_UNSUPPORTED;
  }

  Fb->BackBuf = AllocateZeroPool ((UINTN)Fb->Width * (UINTN)Fb->Height * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
  if (Fb->BackBuf == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  return EFI_SUCCESS;
}

VOID
FbFree (
  IN OUT T5810_FB  *Fb
  )
{
  if (Fb == NULL) {
    return;
  }
  if (Fb->BackBuf != NULL) {
    FreePool (Fb->BackBuf);
    Fb->BackBuf = NULL;
  }
  if (Fb->Gop != NULL && Fb->ModeChanged) {
    (VOID)Fb->Gop->SetMode (Fb->Gop, Fb->OrigModeIndex);
    Fb->ModeChanged = FALSE;
  }
}

VOID
FbPresent (
  IN CONST T5810_FB  *Fb
  )
{
  if (Fb == NULL || Fb->Gop == NULL || Fb->BackBuf == NULL) {
    return;
  }
  (VOID)Fb->Gop->Blt (
                   Fb->Gop,
                   Fb->BackBuf,
                   EfiBltBufferToVideo,
                   0,
                   0,
                   0,
                   0,
                   Fb->Width,
                   Fb->Height,
                   0
                   );
}

VOID
FbClear (
  IN T5810_FB  *Fb,
  IN UINT32    Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Px;
  UINTN                          Total;
  UINTN                          Idx;

  if (Fb == NULL || Fb->BackBuf == NULL) {
    return;
  }
  Px    = MakePixel (Rgb);
  Total = (UINTN)Fb->Width * (UINTN)Fb->Height;
  for (Idx = 0; Idx < Total; Idx++) {
    Fb->BackBuf[Idx] = Px;
  }
}

VOID
FbFillRect (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN INT32     H,
  IN UINT32    Rgb
  )
{
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Px;
  INT32                          X0;
  INT32                          Y0;
  INT32                          X1;
  INT32                          Y1;
  INT32                          Row;
  INT32                          Col;

  if (Fb == NULL || Fb->BackBuf == NULL || W <= 0 || H <= 0) {
    return;
  }

  X0 = (X < 0) ? 0 : X;
  Y0 = (Y < 0) ? 0 : Y;
  X1 = X + W;
  Y1 = Y + H;
  if (X1 > (INT32)Fb->Width) {
    X1 = (INT32)Fb->Width;
  }
  if (Y1 > (INT32)Fb->Height) {
    Y1 = (INT32)Fb->Height;
  }
  if (X0 >= X1 || Y0 >= Y1) {
    return;
  }

  Px = MakePixel (Rgb);
  for (Row = Y0; Row < Y1; Row++) {
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Line = Fb->BackBuf + ((UINTN)Row * (UINTN)Fb->Width);
    for (Col = X0; Col < X1; Col++) {
      Line[Col] = Px;
    }
  }
}

VOID
FbHLine (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN UINT32    Rgb
  )
{
  FbFillRect (Fb, X, Y, W, 1, Rgb);
}

VOID
FbVLine (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     H,
  IN UINT32    Rgb
  )
{
  FbFillRect (Fb, X, Y, 1, H, Rgb);
}

VOID
FbDrawRect (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN INT32     H,
  IN UINT32    Rgb
  )
{
  if (W <= 0 || H <= 0) {
    return;
  }
  FbHLine (Fb, X, Y, W, Rgb);
  FbHLine (Fb, X, Y + H - 1, W, Rgb);
  FbVLine (Fb, X, Y, H, Rgb);
  FbVLine (Fb, X + W - 1, Y, H, Rgb);
}

VOID
FbDimOverlay (
  IN T5810_FB  *Fb
  )
{
  UINTN  Total;
  UINTN  Idx;

  if (Fb == NULL || Fb->BackBuf == NULL) {
    return;
  }
  Total = (UINTN)Fb->Width * (UINTN)Fb->Height;
  for (Idx = 0; Idx < Total; Idx++) {
    Fb->BackBuf[Idx].Red   = (UINT8)(Fb->BackBuf[Idx].Red >> 2);
    Fb->BackBuf[Idx].Green = (UINT8)(Fb->BackBuf[Idx].Green >> 2);
    Fb->BackBuf[Idx].Blue  = (UINT8)(Fb->BackBuf[Idx].Blue >> 2);
  }
}

STATIC
VOID
DrawGlyph8x16 (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN UINT8     Ch,
  IN UINT32    Rgb,
  IN BOOLEAN   Bold
  )
{
  UINTN                          Idx;
  CONST UINT8                    *Rows;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  Px;
  INT32                          Row;
  INT32                          Col;

  if (Ch >= T5810_FONT_FIRST_CHAR && Ch <= T5810_FONT_LAST_ASCII) {
    Idx = (UINTN)(Ch - T5810_FONT_FIRST_CHAR);
  } else if (Ch >= 0x80U && Ch <= 0x87U) {
    Idx = 95U + (UINTN)(Ch - 0x80U);
  } else {
    Idx = (UINTN)('?' - T5810_FONT_FIRST_CHAR);
  }

  Rows = gT5810Font8x16[Idx];
  Px   = MakePixel (Rgb);

  for (Row = 0; Row < (INT32)T5810_FONT_H; Row++) {
    INT32  Py = Y + Row;
    UINT8  Bits;
    if (Py < 0 || Py >= (INT32)Fb->Height) {
      continue;
    }
    Bits = Rows[Row];
    if (Bits == 0) {
      continue;
    }
    if (Bold) {
      Bits = (UINT8)(Bits | (Bits >> 1));
    }
    EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *Line = Fb->BackBuf + ((UINTN)Py * (UINTN)Fb->Width);
    for (Col = 0; Col < (INT32)T5810_FONT_W; Col++) {
      if ((Bits & (0x80U >> Col)) != 0) {
        INT32  PxX = X + Col;
        if (PxX >= 0 && PxX < (INT32)Fb->Width) {
          Line[PxX] = Px;
        }
      }
    }
  }
}

VOID
FbDrawText (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN CONST CHAR8  *Text,
  IN UINT32       Rgb,
  IN INT32        MaxWidthPx,
  IN BOOLEAN      Bold
  )
{
  INT32  CurX;
  INT32  LimitX;
  UINTN  Idx;

  if (Fb == NULL || Fb->BackBuf == NULL || Text == NULL) {
    return;
  }

  CurX   = X;
  LimitX = (MaxWidthPx > 0) ? (X + MaxWidthPx) : (INT32)Fb->Width;

  for (Idx = 0; Text[Idx] != '\0'; Idx++) {
    if (CurX + (INT32)T5810_FONT_W > LimitX) {
      if (MaxWidthPx >= 24 && CurX >= X + 16) {
        // Draw crisp ellipsis dots within available space
        FbFillRect (Fb, LimitX - 10, Y + 12, 2, 2, Rgb);
        FbFillRect (Fb, LimitX - 6,  Y + 12, 2, 2, Rgb);
        FbFillRect (Fb, LimitX - 2,  Y + 12, 2, 2, Rgb);
      }
      break;
    }
    DrawGlyph8x16 (Fb, CurX, Y, (UINT8)Text[Idx], Rgb, Bold);
    CurX += (INT32)T5810_FONT_W;
  }
}

INT32
FbDrawTextWrapped (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN INT32        MaxWidthPx,
  IN INT32        MaxLines,
  IN INT32        LineStepPx,
  IN CONST CHAR8  *Text,
  IN UINT32       Rgb
  )
{
  INT32        MaxChars;
  INT32        LineNum;
  CONST CHAR8  *P;
  CHAR8        LineBuf[128];

  if (Fb == NULL || Text == NULL || MaxWidthPx < (INT32)T5810_FONT_W || MaxLines <= 0) {
    return 0;
  }

  MaxChars = MaxWidthPx / (INT32)T5810_FONT_W;
  if (MaxChars >= (INT32)sizeof (LineBuf)) {
    MaxChars = (INT32)sizeof (LineBuf) - 1;
  }

  P       = Text;
  LineNum = 0;
  while (*P != '\0' && LineNum < MaxLines) {
    INT32  Len     = 0;
    INT32  LastSpc = -1;

    while (*P == ' ') {
      P++;
    }
    if (*P == '\0') {
      break;
    }

    while (P[Len] != '\0' && P[Len] != '\n' && Len < MaxChars) {
      if (P[Len] == ' ') {
        LastSpc = Len;
      }
      Len++;
    }

    if (P[Len] != '\0' && P[Len] != '\n' && LastSpc > 0) {
      Len = LastSpc;
    }

    CopyMem (LineBuf, P, (UINTN)Len);
    LineBuf[Len] = '\0';
    FbDrawText (Fb, X, Y + LineNum * LineStepPx, LineBuf, Rgb, MaxWidthPx, FALSE);

    P += Len;
    if (*P == '\n') {
      P++;
    }
    LineNum++;
  }

  return LineNum;
}

INT32
FbDrawBadge (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN CONST CHAR8  *Label,
  IN UINT32       BgRgb,
  IN UINT32       BdRgb,
  IN UINT32       TxRgb
  )
{
  INT32  TextW;
  INT32  W;
  INT32  H = 20;

  if (Label == NULL) {
    return 0;
  }
  TextW = (INT32)AsciiStrLen (Label) * (INT32)T5810_FONT_W;
  W     = TextW + 12;
  FbFillRect (Fb, X, Y, W, H, BgRgb);
  FbDrawRect (Fb, X, Y, W, H, BdRgb);
  FbDrawText (Fb, X + 6, Y + 2, Label, TxRgb, TextW + 2, FALSE);
  return W;
}

VOID
FbDrawCursor (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y
  )
{
  STATIC CONST CHAR8  *CursorMask[15] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X.....XXXX  ",
    "X..X..X     ",
    "X.X X..X    ",
    "XX  X..X    ",
    "     X..X   ",
    "      XX    "
  };
  INT32  Row;
  INT32  Col;

  for (Row = 0; Row < 15; Row++) {
    for (Col = 0; Col < 12; Col++) {
      CHAR8  C = CursorMask[Row][Col];
      if (C == 'X') {
        FbFillRect (Fb, X + Col, Y + Row, 1, 1, 0x0A0E14U);
      } else if (C == '.') {
        FbFillRect (Fb, X + Col, Y + Row, 1, 1, 0xF8FAFCU);
      }
    }
  }
}

BOOLEAN
RectContains (
  IN T5810_RECT  R,
  IN INT32       X,
  IN INT32       Y
  )
{
  return (BOOLEAN)(X >= R.X && X < (R.X + R.W) && Y >= R.Y && Y < (R.Y + R.H));
}
