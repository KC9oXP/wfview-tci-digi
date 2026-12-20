/* CRC-14 used by FT8/FT4 (polynomial 0x2757), same result as WSJT-X's
   boost::augmented_crc<14,0x2757>.  Written for wfview TCI Digi (GPLv3). */
#include <stdbool.h>
static unsigned aug_crc14(const unsigned char *d, int n)
{
    unsigned reg = 0;
    for (int i = 0; i < n; ++i)
        for (int b = 7; b >= 0; --b) {
            unsigned top = (reg >> 13) & 1u;
            reg = ((reg << 1) | ((d[i] >> b) & 1u)) & 0x3FFFu;
            if (top) reg ^= 0x2757u;
        }
    return reg;
}
short crc14(unsigned char const *data, int length) { return (short)aug_crc14(data, length); }
bool crc14_check(unsigned char const *data, int length) { return aug_crc14(data, length) == 0; }
