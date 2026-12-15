#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using std::vector;
using std::FILE;

static const int CODE_BITS   = 32;
static const unsigned long TOP              = 0xFFFFFFFFUL;
static const unsigned long HALF            = 0x80000000UL;
static const unsigned long QUARTER        = 0x40000000UL;
static const unsigned long THREE_QUART = 0xC0000000UL;

static const int NSYM      = 257;     // 256 байт + EOF
static const int EOF_SYM = 256;


class BitWriter {
public:
    FILE* f;
    unsigned char buf;
    int nbits;

    BitWriter(FILE* file) {
        f = file;
        buf = 0;
        nbits = 0;
    }

    void writeBit(int bit) {
        buf = (unsigned char)((buf << 1) | (bit & 1));
        nbits++;
        if (nbits == 8) {
                fputc(buf, f);
                buf = 0;
                nbits = 0;
        }
    }

    void writeBitPlusFollow(int bit, int follow) {
        int i;
        writeBit(bit);
        for (i = 0; i < follow; i++) {
                writeBit(bit ^ 1);
        }
    }

    void flush() {
        while (nbits != 0) {
                writeBit(0);
        }
    }
};

class BitReader {
public:
    FILE* f;
    unsigned char buf;
    int nbits;

    BitReader(FILE* file) {
        f = file;
        buf = 0;
        nbits = 0;
    }

    int readBit() {
        int c;
        if (nbits == 0) {
                c = fgetc(f);
                if (c == EOF) {
                    return 0;
                }
                buf = (unsigned char)c;
                nbits = 8;
        }
        nbits--;
        return (buf >> nbits) & 1;
    }
};


class Model {
public:
    vector<unsigned long> freq;
    vector<unsigned long> cum;
    unsigned long total;

    Model() {
        int i;
        unsigned long c;
        freq.resize(NSYM);
        cum.resize(NSYM + 1);
        for (i = 0; i < NSYM; i++) {
                freq[i] = 1;
        }
        c = 0;
        for (i = 0; i < NSYM; i++) {
                cum[i] = c;
                c += freq[i];
        }
        cum[NSYM] = c;
        total = c;
    }

    void rebuildCum() {
        int i;
        unsigned long c;
        c = 0;
        for (i = 0; i < NSYM; i++) {
                cum[i] = c;
                c += freq[i];
        }
        cum[NSYM] = c;
        total = c;
    }

    
    void getRange(int sym, unsigned long* c_lo,
                        unsigned long* c_hi, unsigned long* tot) {
        *c_lo = cum[sym];
        *c_hi = cum[sym + 1];
        *tot   = total;
    }

    int findSymbol(unsigned long value) {
        int lo, hi, mid;
        lo = 0;
        hi = NSYM - 1;
        while (lo < hi) {
                mid = (lo + hi + 1) >> 1;
                if (cum[mid] <= value) {
                    lo = mid;
                } else {
                    hi = mid - 1;
                }
        }
        return lo;
    }

    void update(int sym) {
        int i;
        freq[sym]++;
        total++;
        for (i = sym + 1; i <= NSYM; i++) {
                cum[i]++;
        }
        if (total > (1UL << 24)) {
                for (i = 0; i < NSYM; i++) {
                    freq[i] = (freq[i] + 1) >> 1;
                }
                rebuildCum();
        }
    }
};


static void compressFile(const char* inPath, const char* outPath) {
    FILE* fin;
    FILE* fout;
    Model model;
    BitWriter bw(fout);
    unsigned long low, high;
    int pending;
    int c;
    unsigned long c_lo, c_hi, tot, rng;

    fin = fopen(inPath, "rb");
    if (!fin) {
        fprintf(stderr, "не могу открыть %s\n", inPath);
        exit(1);
    }
    fout = fopen(outPath, "wb");
    if (!fout) {
        fprintf(stderr, "не могу создать %s\n", outPath);
        fclose(fin);
        exit(1);
    }

    bw.f = fout;
    low = 0;
    high = TOP;
    pending = 0;

    c = fgetc(fin);
    while (c != EOF) {
        model.getRange(c, &c_lo, &c_hi, &tot);
        rng = high - low + 1;
        high = low + (rng * c_hi) / tot - 1;
        low   = low + (rng * c_lo) / tot;

        for (;;) {
                if (high < HALF) {
                    bw.writeBitPlusFollow(0, pending);
                    pending = 0;
                } else if (low >= HALF) {
                    bw.writeBitPlusFollow(1, pending);
                    pending = 0;
                    low   -= HALF;
                    high -= HALF;
                } else if (low >= QUARTER && high < THREE_QUART) {
                    pending++;
                    low   -= QUARTER;
                    high -= QUARTER;
                } else {
                    break;
                }
                low   = (low << 1) & TOP;
                high = ((high << 1) & TOP) | 1UL;
        }

        model.update(c);
        c = fgetc(fin);
    }
    fclose(fin);

    // Кодируем EOF
    model.getRange(EOF_SYM, &c_lo, &c_hi, &tot);
    rng = high - low + 1;
    high = low + (rng * c_hi) / tot - 1;
    low   = low + (rng * c_lo) / tot;

    for (;;) {
        if (high < HALF) {
                bw.writeBitPlusFollow(0, pending);
                pending = 0;
        } else if (low >= HALF) {
                bw.writeBitPlusFollow(1, pending);
                pending = 0;
                low   -= HALF;
                high -= HALF;
        } else if (low >= QUARTER && high < THREE_QUART) {
                pending++;
                low   -= QUARTER;
                high -= QUARTER;
        } else {
                break;
        }
        low   = (low << 1) & TOP;
        high = ((high << 1) & TOP) | 1UL;
    }

    // Финализация
    pending++;
    if (low < QUARTER) {
        bw.writeBitPlusFollow(0, pending);
    } else {
        bw.writeBitPlusFollow(1, pending);
    }
    bw.flush();
    fclose(fout);
}


static void decompressFile(const char* inPath, const char* outPath) {
    FILE* fin;
    FILE* fout;
    Model model;
    BitReader br(fin);
    unsigned long low, high, code;
    int i;
    int sym;
    unsigned long c_lo, c_hi, tot, rng, value;
    int done;

    fin = fopen(inPath, "rb");
    if (!fin) {
        fprintf(stderr, "не могу открыть %s\n", inPath);
        exit(1);
    }
    fout = fopen(outPath, "wb");
    if (!fout) {
        fprintf(stderr, "не могу создать %s\n", outPath);
        fclose(fin);
        exit(1);
    }

    br.f = fin;
    low = 0;
    high = TOP;
    code = 0;
    for (i = 0; i < CODE_BITS; i++) {
        code = (code << 1) | (unsigned long)br.readBit();
    }

    done = 0;
    while (!done) {
        rng = high - low + 1;
        value = ((code - low + 1) * model.total - 1) / rng;
        sym = model.findSymbol(value);

        if (sym == EOF_SYM) {
                done = 1;
        } else {
                fputc(sym, fout);
                model.update(sym);
        }

        model.getRange(sym, &c_lo, &c_hi, &tot);
        rng = high - low + 1;
        high = low + (rng * c_hi) / tot - 1;
        low   = low + (rng * c_lo) / tot;

        for (;;) {
                if (high < HALF) {   
                } else if (low >= HALF) {
                    low   -= HALF;
                    high -= HALF;
                    code -= HALF;
                } else if (low >= QUARTER && high < THREE_QUART) {
                    low   -= QUARTER;
                    high -= QUARTER;
                    code -= QUARTER;
                } else {
                    break;
                }
                low   = (low << 1) & TOP;
                high = ((high << 1) & TOP) | 1UL;
                code = ((code << 1) & TOP) | (unsigned long)br.readBit();
        }
    }

    fclose(fin);
    fclose(fout);
}

int main(int argc, char** argv) {
    if (argc != 4) {
        printf("Использование:\n");
        printf("   %s compress     <input> <output>\n", argv[0]);
        printf("   %s decompress <input> <output>\n", argv[0]);
        return 1;
    }

    if (strcmp(argv[1], "compress") == 0) {
        compressFile(argv[2], argv[3]);
    } else if (strcmp(argv[1], "decompress") == 0) {
        decompressFile(argv[2], argv[3]);
    } else {
        printf("Неизвестный режим: %s\n", argv[1]);
        return 1;
    }
    return 0;
}