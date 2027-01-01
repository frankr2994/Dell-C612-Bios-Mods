// Whole mV representable by the OC mailbox, independent of A34 Setup's
// own numeric fields. These are data format bounds, not voltage guidance.
// 1024 units per volt. Offset [31:21] is signed, target [19:8] unsigned.
#define T5810_MIN_FIVR_OFFSET_MV    (-(1024 * 1000 / 1024))
#define T5810_MAX_FIVR_OFFSET_MV    ((1023 * 1000 + 512) / 1024)
#define T5810_MAX_FIVR_TARGET_MV    ((4095 * 1000 + 512) / 1024)
#define T5810_MAX_CORE_OVERRIDE_MV  T5810_MAX_FIVR_TARGET_MV
#define T5810_MAX_CLR_OVERRIDE_MV   T5810_MAX_FIVR_TARGET_MV
