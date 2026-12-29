/*
 * Host check of the online update's inputs with the program's own C code
 * (0.9.38), for the tooling cross-check and the proof preparation:
 *
 *   update-check MANIFEST PUBHEX CHANNEL [ARCHIVE.lha]
 *
 * Verifies the manifest against the 64-hex-digit public key and the
 * channel exactly as AmiCrab does (oc_update_manifest_verify); with an
 * archive, checks its size and SHA-256 against the manifest, lists it
 * (oc_lha_list) and checks the table (oc_lha_check). Exit 0 when all of it
 * passes; the first line of the output is the verdict.
 */
#include <stdio.h>
#include <string.h>

#include "openclaw/oc_lha.h"
#include "openclaw/oc_sha256.h"
#include "openclaw/oc_update_manifest.h"
#include "openclaw/oc_update_online.h"

static char manifest_text[OC_UPDATE_MANIFEST_MAX + 2U];
static oc_update_offer offer;
static oc_lha_table table;

static long file_read(void *user, unsigned long offset, unsigned char *buffer, size_t length)
{
    FILE *file;
    file = (FILE *)user;
    if (fseek(file, (long)offset, SEEK_SET) != 0) return -1L;
    return (long)fread(buffer, 1U, length, file);
}

static int hex_byte(const char *p, unsigned char *out)
{
    int v;
    int i;
    v = 0;
    for (i = 0; i < 2; i++) {
        char c;
        c = p[i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= c - '0';
        else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
        else return 0;
    }
    *out = (unsigned char)v;
    return 1;
}

int main(int argc, char **argv)
{
    oc_update_trust trust;
    oc_update_manifest manifest;
    oc_update_manifest_result result;
    char detail[160];
    FILE *file;
    size_t length;
    unsigned int i;
    if (argc != 4 && argc != 5) {
        fprintf(stderr, "usage: update-check MANIFEST PUBHEX CHANNEL [ARCHIVE.lha]\n");
        return 2;
    }
    memset(&trust, 0, sizeof(trust));
    trust.present = 1;
    trust.channel = argv[3];
    if (strlen(argv[2]) != 64U) { printf("FAIL bad public key\n"); return 1; }
    for (i = 0U; i < 32U; i++)
        if (!hex_byte(argv[2] + i * 2U, &trust.key[i])) { printf("FAIL bad public key\n"); return 1; }
    file = fopen(argv[1], "rb");
    if (file == NULL) { printf("FAIL cannot read manifest\n"); return 1; }
    length = fread(manifest_text, 1U, sizeof(manifest_text), file);
    fclose(file);
    result = oc_update_manifest_verify(manifest_text, length, &trust, &offer, detail, sizeof(detail));
    if (result != OC_UPDATE_MANIFEST_OK) { printf("FAIL manifest %d: %s\n", (int)result, detail); return 1; }
    if (!oc_update_online_manifest(&offer, &manifest, detail, sizeof(detail))) {
        printf("FAIL files: %s\n", detail);
        return 1;
    }
    if (argc == 5) {
        oc_sha256 sha;
        unsigned char digest[OC_SHA256_DIGEST_BYTES];
        unsigned char block[4096];
        char hex[65];
        unsigned long size;
        size_t got;
        oc_lha_result lha;
        file = fopen(argv[4], "rb");
        if (file == NULL) { printf("FAIL cannot read archive\n"); return 1; }
        oc_sha256_init(&sha);
        size = 0UL;
        while ((got = fread(block, 1U, sizeof(block), file)) > 0U) {
            oc_sha256_update(&sha, block, got);
            size += (unsigned long)got;
        }
        oc_sha256_final(&sha, digest);
        for (i = 0U; i < 32U; i++) sprintf(hex + i * 2U, "%02x", digest[i]);
        if (size != offer.archive_size || strcmp(hex, offer.archive_sha256) != 0) {
            fclose(file);
            printf("FAIL archive size or SHA-256 differs\n");
            return 1;
        }
        lha = oc_lha_list(file_read, file, size, &table);
        fclose(file);
        if (lha == OC_LHA_OK) lha = oc_lha_check(&table, &offer, detail, sizeof(detail));
        else strcpy(detail, oc_lha_result_text(lha));
        if (lha != OC_LHA_OK) { printf("FAIL archive %d: %s\n", (int)lha, detail); return 1; }
    }
    printf("OK %s+%u %s files=%u notes=%u entries=%u\n", offer.version_text, offer.version.build, offer.channel,
        offer.file_count, offer.note_count, table.count);
    return 0;
}
