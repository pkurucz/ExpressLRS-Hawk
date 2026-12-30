#include "LR2021.h"
#include "LR2021PRAM.h"
#include "LR2021_hal.h"
#include "LR2021_Regs.h"
#include "SPIEx.h"
#include "logging.h"

extern LR2021Hal hal;

#define LR20XX_PRAM_BASE_ADDRESS ( 0x801000 )
#define LR20XX_PRAM_MAGIC_ADDRESS ( 0x800FF8 )
#define LR20XX_PRAM_VERSION_ADDRESS ( 0x800FFC )
#define LR20XX_PRAM_MAGIC_VALUE ( 0x600DB002 )

uint16_t LR2021Driver::WriteRegMem32(const uint32_t address, const uint32_t* buffer, const uint8_t length, const SX12XX_Radio_Number_t radioNumber)
{
    WORD_ALIGNED_ATTR uint8_t OutBuffer[5 + 32 * sizeof(uint32_t)] {
        (uint8_t)(LR2021_REGMEM_WRITE_REGMEM32_OC >> 8),
        (uint8_t)(LR2021_REGMEM_WRITE_REGMEM32_OC),
        (uint8_t)(address >> 16),
        (uint8_t)(address >> 8),
        (uint8_t)(address),
    };

    for(uint16_t index = 0; index < length; index++)
    {
        uint8_t* cdata_local = &OutBuffer[5 + index * sizeof( uint32_t )];

        cdata_local[0] = ( uint8_t ) ( buffer[index] >> 24 );
        cdata_local[1] = ( uint8_t ) ( buffer[index] >> 16 );
        cdata_local[2] = ( uint8_t ) ( buffer[index] >> 8 );
        cdata_local[3] = ( uint8_t ) ( buffer[index] >> 0 );
    }

    const uint32_t size = length * sizeof(uint32_t) + 5;

    hal.WaitOnBusy(radioNumber);
    SPIEx.read(radioNumber, OutBuffer, size);
    while (!hal.WaitOnBusy(radioNumber))
    {
        delay(1);
    }
    return OutBuffer[0] << 8 | OutBuffer[1];
}

uint16_t LR2021Driver::LoadPatchRAM(const SX12XX_Radio_Number_t radioNumber)
{
    // MAX SPI buffer size is 64 bytes, so we do 12 x 32-bit words + command overhard
    constexpr uint8_t PRAM_CHUNK_SIZE = 12;

    // The PRAM is written in n chunks of the size above
    constexpr uint32_t n_chunks = sizeof(pram_lr2021) / (PRAM_CHUNK_SIZE * sizeof(uint32_t));

    // Write all blocks of chunk words
    for( uint32_t index_32_word_block = 0; index_32_word_block < n_chunks; index_32_word_block++ )
    {
        const uint32_t *local_buffer  = pram_lr2021 + ( index_32_word_block * PRAM_CHUNK_SIZE );
        const uint32_t local_address = LR20XX_PRAM_BASE_ADDRESS + ( index_32_word_block * PRAM_CHUNK_SIZE * sizeof(uint32_t) );
        const uint16_t ret = WriteRegMem32(local_address, local_buffer, PRAM_CHUNK_SIZE, radioNumber);
        DBGLN("LR2021 PRAM chunk %u status=%x", index_32_word_block, ret);
        if ((ret & 0x400) != 0x400) return ret;
    }

    // Check if there are remaining words to write and if so, write it in a single call
    constexpr uint8_t n_remaining_words = (sizeof(pram_lr2021) / sizeof(uint32_t)) - (n_chunks * PRAM_CHUNK_SIZE);
    if( n_remaining_words > 0 )
    {
        const uint32_t *local_buffer  = pram_lr2021 + ( n_chunks * PRAM_CHUNK_SIZE );
        constexpr uint32_t local_address = LR20XX_PRAM_BASE_ADDRESS + ( n_chunks * PRAM_CHUNK_SIZE * sizeof(uint32_t) );
        const uint16_t ret = WriteRegMem32(local_address, local_buffer, n_remaining_words, radioNumber);
        if ((ret & 0x400) != 0x400) return ret;
    }

    constexpr uint8_t enable = 0;
    return hal.WriteCommand(LR2021_PATCH_ENABLE_PRAM_OC, &enable, 1, radioNumber, 10000);
}

bool LR2021Driver::VerifyPatchRAM(const SX12XX_Radio_Number_t radioNumber)
{
    constexpr uint16_t READ_REGMEM32 = 0x0106;
    auto readWord = [&](uint32_t address, uint32_t *value) {
        const uint8_t request[] {
            static_cast<uint8_t>(address >> 16),
            static_cast<uint8_t>(address >> 8),
            static_cast<uint8_t>(address),
            1,
        };
        if ((hal.WriteCommand(READ_REGMEM32, request, sizeof(request), radioNumber, 10000) & 0x400) != 0x400)
        {
            return false;
        }

        uint8_t response[6] {};
        hal.ReadCommand(response, sizeof(response), radioNumber);
        *value = (static_cast<uint32_t>(response[2]) << 24) |
                 (static_cast<uint32_t>(response[3]) << 16) |
                 (static_cast<uint32_t>(response[4]) << 8) |
                 static_cast<uint32_t>(response[5]);
        return true;
    };

    uint32_t magic = 0;
    uint32_t version = 0;
    if (!readWord(LR20XX_PRAM_MAGIC_ADDRESS, &magic) ||
        !readWord(LR20XX_PRAM_VERSION_ADDRESS, &version) ||
        magic != LR20XX_PRAM_MAGIC_VALUE ||
        version != pram_lr2021[1])
    {
        DBGLN("LR2021 PRAM verification failed magic=%x version=%x expected=%x", magic, version, pram_lr2021[1]);
        return false;
    }

    DBGLN("LR2021 PRAM verified magic=%x type=%x version=%x",
        magic, (version >> 16) & 0xFF, (version >> 8) & 0xFF);
    return true;
}
