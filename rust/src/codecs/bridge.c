/* Граница Rust и LZMA SDK. Состояние словаря принадлежит одному читателю.
 * Входные и выходные буферы заимствуются только на время вызова. */
#include <stdlib.h>
#include <string.h>
#include "sdk/Lzma2Dec.h"
#include "sdk/Lzma2Enc.h"

static void *allocate(ISzAllocPtr a, size_t n) { (void)a; return malloc(n); }
static void release(ISzAllocPtr a, void *p) { (void)a; free(p); }
static const ISzAlloc mem = { allocate, release };

typedef struct {
    int second;
    CLzma2Dec state;
} Decoder;

/* Освобождает также частично созданное состояние при нехватке памяти. */
void zyl_sdk_free(Decoder *d) {
    Lzma2Dec_Free(&d->state, &mem);
    free(d);
}

/* Принимает один байт свойств LZMA2 либо пять байт LZMA. */
Decoder *zyl_sdk_new(int second, const Byte *props) {
    Decoder *d = (Decoder *)calloc(1, sizeof(Decoder));
    if (!d) return NULL;
    d->second = second;
    Lzma2Dec_Construct(&d->state);
    if (second ? Lzma2Dec_Allocate(&d->state, props[0], &mem)
               : LzmaDec_Allocate(&d->state.decoder, props, 5, &mem)) {
        zyl_sdk_free(d);
        return NULL;
    }
    if (second) Lzma2Dec_Init(&d->state);
    else LzmaDec_Init(&d->state.decoder);
    return d;
}

/* Возвращает число использованных байтов через размеры, ошибку отрицательным кодом. */
int zyl_sdk_step(Decoder *d, const Byte *src, size_t *in, Byte *dst, size_t *out, int last) {
    ELzmaStatus st;
    SRes res = d->second
        ? Lzma2Dec_DecodeToBuf(&d->state, dst, out, src, in, LZMA_FINISH_ANY, &st)
        : LzmaDec_DecodeToBuf(&d->state.decoder, dst, out, src, in,
              last ? LZMA_FINISH_END : LZMA_FINISH_ANY, &st);
    if (res) return -res;
    return st == LZMA_STATUS_FINISHED_WITH_MARK ||
           (last && st == LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK);
}

/* Кодирует независимый блок LZMA2 либо полный файл Alone с маркером конца. */
int zyl_sdk_pack(int second, unsigned level, unsigned dict, const Byte *src,
                 size_t n, Byte *dst, size_t *out) {
    CLzma2EncProps props;
    Lzma2EncProps_Init(&props);
    props.lzmaProps.level = (int)level;
    props.lzmaProps.dictSize = dict;
    props.lzmaProps.numThreads = 1;
    props.lzmaProps.reduceSize = n;
    if (level < 8) {
        props.lzmaProps.algo = 0;
        props.lzmaProps.btMode = 0;
        props.lzmaProps.mc = 16;
    }
    if (!second) {
        size_t len = 5;
        if (*out < 13) return SZ_ERROR_OUTPUT_EOF;
        *out -= 13;
        memset(dst + 5, 255, 8);
        SRes res = LzmaEncode(dst + 13, out, src, n, &props.lzmaProps,
                              dst, &len, 1, NULL, &mem, &mem);
        *out += 13;
        return res;
    }
    CLzma2EncHandle enc = Lzma2Enc_Create(&mem, &mem);
    if (!enc) return SZ_ERROR_MEM;
    SRes res = Lzma2Enc_SetProps(enc, &props);
    if (!res) res = Lzma2Enc_Encode2(enc, NULL, dst, out, NULL, src, n, NULL);
    Lzma2Enc_Destroy(enc);
    return res;
}
