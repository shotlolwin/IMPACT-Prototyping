/*
 * sd_spi.c
 *
 *  Created on: Nov 23, 2026
 *      Author: shotl
 */



#include "sd_spi.h"

/* SPI handle is defined in main.c */
extern SPI_HandleTypeDef hspi1;

/* SD card chip select */
#define SD_CS_PORT GPIOB
#define SD_CS_PIN  GPIO_PIN_6
extern volatile uint8_t sd_init_complete;
extern volatile uint32_t sd_init_attempts;
extern volatile uint8_t sd_cmd55_response;
extern volatile uint8_t sd_acmd41_response;
extern volatile uint8_t sd_cmd58_r1;
extern volatile uint8_t sd_ocr[4];
extern volatile uint8_t sd_card_type;
extern volatile uint8_t sd_cmd8_r1;
extern volatile uint8_t sd_cmd8_r7[4];
// Select the SD card
static void SD_Select(void)
{
    HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_RESET);
}

// Deselect the SD card
static void SD_Deselect(void)
{
    HAL_GPIO_WritePin(SD_CS_PORT, SD_CS_PIN, GPIO_PIN_SET);
}

// Transmit one byte and receive one byte simultaneously
static uint8_t SPI_Transfer(uint8_t data)
{
    uint8_t received = 0xFF;

    volatile HAL_StatusTypeDef spi_status;

    spi_status = HAL_SPI_TransmitReceive(
        &hspi1,
        &data,
        &received,
        1,
        100
    );

    if (spi_status != HAL_OK)
    {
        return 0xFE;
    }

    return received;
}
static uint8_t SD_SendCommand(uint8_t cmd, uint32_t arg, uint8_t crc)
{
    uint8_t response = 0xFF;

    uint8_t command[6];

    command[0] = 0x40 | cmd;
    command[1] = (arg >> 24) & 0xFF;
    command[2] = (arg >> 16) & 0xFF;
    command[3] = (arg >> 8) & 0xFF;
    command[4] = arg & 0xFF;
    command[5] = crc;

    SD_Select();

    // Transmit the six-byte command packet
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for the R1 response
    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    SD_Deselect();

    // Send additional clock pulses
    SPI_Transfer(0xFF);

    return response;
}
static uint8_t SD_CMD55(void)
{
    return SD_SendCommand(55, 0x00000000, 0x01);
}

static uint8_t SD_ACMD41(void)
{
    return SD_SendCommand(41, 0x40000000, 0x01);
}
static void SD_InitializeCard(void)
{
    sd_init_complete = 0;
    sd_init_attempts = 0;

    // Try initialization up to 1000 times
    for (uint32_t i = 0; i < 1000; i++)
    {
        sd_init_attempts++;

        // Step 1: Tell the card the next command is an ACMD
        sd_cmd55_response = SD_CMD55();

        // Check whether CMD55 was accepted
        if (sd_cmd55_response != 0x01 &&
            sd_cmd55_response != 0x00)
        {
            break;
        }

        // Step 2: Request card initialization
        sd_acmd41_response = SD_ACMD41();

        // Step 3: Check whether initialization is complete
        if (sd_acmd41_response == 0x00)
        {
            sd_init_complete = 1;
            break;
        }

        // An R1 value of 0x01 means the card is still idle
        if (sd_acmd41_response != 0x01)
        {
            break;
        }

        // Give the card time to initialize
        HAL_Delay(10);
    }
}


static void SD_ReadOCR(void)
{
    uint8_t response = 0xFF;

    uint8_t command[6] = {
        0x7A, 0x00, 0x00, 0x00, 0x00, 0x01
    };

    SD_Select();

    // Send CMD58
    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    // Wait for R1
    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    sd_cmd58_r1 = response;

    // Read the four OCR bytes while CS remains LOW
    if (sd_cmd58_r1 == 0x00)
    {
        for (int i = 0; i < 4; i++)
        {
            sd_ocr[i] = SPI_Transfer(0xFF);
        }

        // Extract CCS, bit 6 of OCR byte 0
        sd_card_type = (sd_ocr[0] & 0x40) ? 1 : 0;
    }

    SD_Deselect();
    SPI_Transfer(0xFF);
}

uint8_t SD_CardInit(void)
{
    uint8_t cmd0_response;
    uint8_t r7[4];

    sd_init_complete = 0;
    sd_card_type = 0;

    // Step 1: Provide at least 80 clock pulses with CS HIGH
    SD_Deselect();

    for (int i = 0; i < 10; i++)
    {
        SPI_Transfer(0xFF);
    }

    // Step 2: Send CMD0 to reset the card
    cmd0_response = SD_SendCommand(0, 0x00000000, 0x95);

    if (cmd0_response != 0x01)
    {
        return 0;
    }

    HAL_Delay(10);

    // Step 3: Send CMD8 and read its four-byte R7 response
    uint8_t command[6] = {
        0x48, 0x00, 0x00, 0x01, 0xAA, 0x87
    };

    SD_Select();

    for (int i = 0; i < 6; i++)
    {
        SPI_Transfer(command[i]);
    }

    sd_cmd8_r1 = 0xFF;

    for (int i = 0; i < 10; i++)
    {
        sd_cmd8_r1 = SPI_Transfer(0xFF);

        if ((sd_cmd8_r1 & 0x80) == 0)
        {
            break;
        }
    }

    if (sd_cmd8_r1 != 0x01)
    {
        SD_Deselect();
        SPI_Transfer(0xFF);
        return 0;
    }

    for (int i = 0; i < 4; i++)
    {
        r7[i] = SPI_Transfer(0xFF);
        sd_cmd8_r7[i] = r7[i];
    }

    SD_Deselect();
    SPI_Transfer(0xFF);

    // Verify voltage acceptance and check pattern
    if (r7[2] != 0x01 || r7[3] != 0xAA)
    {
        return 0;
    }

    // Step 4: Initialize using CMD55 and ACMD41
    SD_InitializeCard();

    if (sd_init_complete != 1)
    {
        return 0;
    }

    // Step 5: Read OCR using CMD58
    SD_ReadOCR();

    if (sd_cmd58_r1 != 0x00)
    {
        return 0;
    }

    // This driver currently supports SDHC/SDXC block addressing
    if (sd_card_type != 1)
    {
        return 0;
    }

    return 1;
}
static uint8_t SD_SendCommandSelected(uint8_t cmd, uint32_t arg, uint8_t crc)
{
    uint8_t response = 0xFF;

    SPI_Transfer(0xFF);

    SPI_Transfer(0x40 | cmd);
    SPI_Transfer((arg >> 24) & 0xFF);
    SPI_Transfer((arg >> 16) & 0xFF);
    SPI_Transfer((arg >> 8) & 0xFF);
    SPI_Transfer(arg & 0xFF);
    SPI_Transfer(crc);

    for (int i = 0; i < 10; i++)
    {
        response = SPI_Transfer(0xFF);

        if ((response & 0x80) == 0)
        {
            break;
        }
    }

    return response;
}

uint8_t SD_ReadBlocks(uint8_t *buffer, uint32_t block_address, uint32_t count)
{
    if (buffer == NULL || count == 0)
    {
        return 0;
    }

    for (uint32_t i = 0; i < count; i++)
    {
        uint32_t address = block_address + i;
        uint8_t response;
        uint8_t token = 0xFF;

        SD_Select();

        // Send CMD17: Read single block
        response = SD_SendCommandSelected(17, address, 0x01);

        if (response != 0x00)
        {
            SD_Deselect();
            SPI_Transfer(0xFF);
            return 0;
        }

        // Wait for the data token (0xFE)
        for (uint32_t timeout = 0; timeout < 100000; timeout++)
        {
            token = SPI_Transfer(0xFF);

            if (token != 0xFF)
            {
                break;
            }
        }

        if (token != 0xFE)
        {
            SD_Deselect();
            SPI_Transfer(0xFF);
            return 0;
        }

        // Read the 512-byte sector
        for (uint32_t j = 0; j < 512; j++)
        {
            buffer[(i * 512) + j] = SPI_Transfer(0xFF);
        }

        // Discard the two CRC bytes
        SPI_Transfer(0xFF);
        SPI_Transfer(0xFF);

        SD_Deselect();
        SPI_Transfer(0xFF);
    }

    return 1;
}

uint8_t SD_WriteBlocks(const uint8_t *buffer, uint32_t block_address, uint32_t count)
{
    if (buffer == NULL || count == 0)
    {
        return 0;
    }

    for (uint32_t i = 0; i < count; i++)
    {
        uint32_t address = block_address + i;
        uint8_t response;
        uint8_t data_response;
        uint8_t busy = 0x00;

        SD_Select();

        // Send CMD24: Write single block
        response = SD_SendCommandSelected(24, address, 0x01);

        if (response != 0x00)
        {
            SD_Deselect();
            SPI_Transfer(0xFF);
            return 0;
        }

        // Send the start block token
        SPI_Transfer(0xFE);

        // Send 512 bytes of data
        for (uint32_t j = 0; j < 512; j++)
        {
            SPI_Transfer(buffer[(i * 512) + j]);
        }

        // Send two dummy CRC bytes
        SPI_Transfer(0xFF);
        SPI_Transfer(0xFF);

        // Read the data response
        data_response = 0xFF;

        for (int timeout = 0; timeout < 100; timeout++)
        {
            data_response = SPI_Transfer(0xFF);

            if (data_response != 0xFF)
            {
                break;
            }
        }

        if ((data_response & 0x1F) != 0x05)
        {
            SD_Deselect();
            SPI_Transfer(0xFF);
            return 0;
        }

        // Wait for the card to finish writing
        for (uint32_t timeout = 0; timeout < 100000; timeout++)
        {
            busy = SPI_Transfer(0xFF);

            if (busy == 0xFF)
            {
                break;
            }
        }

        if (busy != 0xFF)
        {
            SD_Deselect();
            SPI_Transfer(0xFF);
            return 0;
        }

        SD_Deselect();
        SPI_Transfer(0xFF);
    }

    return 1;
}

uint8_t SD_GetCardInfo(uint32_t *sector_count)
{
    uint8_t response;
    uint8_t token = 0xFF;
    uint8_t csd[16];

    if (sector_count == NULL)
    {
        return 0;
    }

    SD_Select();

    // CMD9: Request the CSD register
    response = SD_SendCommandSelected(9, 0, 0x01);

    if (response != 0x00)
    {
        SD_Deselect();
        SPI_Transfer(0xFF);
        return 0;
    }

    // Wait for the data token
    for (uint32_t timeout = 0; timeout < 100000; timeout++)
    {
        token = SPI_Transfer(0xFF);

        if (token != 0xFF)
        {
            break;
        }
    }

    if (token != 0xFE)
    {
        SD_Deselect();
        SPI_Transfer(0xFF);
        return 0;
    }

    // Read the 16-byte CSD register
    for (int i = 0; i < 16; i++)
    {
        csd[i] = SPI_Transfer(0xFF);
    }

    // Discard CRC bytes
    SPI_Transfer(0xFF);
    SPI_Transfer(0xFF);

    SD_Deselect();
    SPI_Transfer(0xFF);

    // Verify CSD structure version 2.0
    if ((csd[0] >> 6) != 1)
    {
        return 0;
    }

    // Extract C_SIZE
    uint32_t c_size =
        ((uint32_t)(csd[7] & 0x3F) << 16) |
        ((uint32_t)csd[8] << 8) |
        csd[9];

    // Calculate capacity in 512-byte sectors
    *sector_count = (c_size + 1) * 1024;

    return 1;
}
