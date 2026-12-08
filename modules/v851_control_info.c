#include "v851_control_info.h"

#if v851PROTOCOL_ENABLED

#include <string.h>
#include "t5l_stc.h"

#pragma optimize(9, size)

#define V851_CONTROL_MAPPED_ENABLED              0x01U
#define V851_CONTROL_MAPPED_SECONDARY            0x02U
#define V851_CONTROL_MAPPED_TERTIARY             0x04U

#define V851_CONTROL_HOURS_EXHAUST               0U
#define V851_CONTROL_HOURS_HUMI_INTERVAL         1U
#define V851_CONTROL_HOURS_HUMI_RUNNING          2U

static uint8_t xdata v851_control_report_shadow[V851_CONTROL_COUNT]
                                                [V851_CONTROL_REPORT_MAX_BYTES];
static uint16_t v851_control_report_shadow_valid_mask;

static uint16_t V851ControlInfoReadBe16(const uint8_t *bytes)
{
    return (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
}

static void V851ControlInfoWriteBe16(uint8_t *bytes, uint16_t value)
{
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

static uint8_t V851ControlInfoIndex(uint8_t struct_type)
{
    if((struct_type < V851_TLV_STRUCT_EXHAUST) ||
       (struct_type > V851_TLV_STRUCT_FILTER))
    {
        return 0xFFU;
    }
    return (uint8_t)(struct_type - V851_TLV_STRUCT_EXHAUST);
}

uint8_t V851ControlInfoReportStructType(uint8_t report_index)
{
    if(report_index == V851_CONTROL_ENVIRONMENT_INDEX)
    {
        return V851_TLV_STRUCT_ENVIRONMENT;
    }
    if((report_index >= V851_CONTROL_ACTUATOR_BASE_INDEX) &&
       (report_index < V851_CONTROL_SETTINGS_INDEX))
    {
        return (uint8_t)(V851_TLV_STRUCT_EXHAUST + report_index -
                         V851_CONTROL_ACTUATOR_BASE_INDEX);
    }
    if(report_index == V851_CONTROL_SETTINGS_INDEX)
    {
        return V851_TLV_STRUCT_SETTINGS;
    }
    return 0U;
}

static uint32_t V851ControlInfoCommandAddress(uint8_t struct_type)
{
    switch(struct_type)
    {
        case V851_TLV_STRUCT_EXHAUST:
            return V851_CONTROL_COMMAND_EXHAUST_ADDR;
        case V851_TLV_STRUCT_LIGHT:
            return V851_CONTROL_COMMAND_LIGHT_ADDR;
        case V851_TLV_STRUCT_UVB:
            return V851_CONTROL_COMMAND_UVB_ADDR;
        case V851_TLV_STRUCT_ANION:
            return V851_CONTROL_COMMAND_ANION_ADDR;
        case V851_TLV_STRUCT_PLASMA:
            return V851_CONTROL_COMMAND_PLASMA_ADDR;
        case V851_TLV_STRUCT_CLIMATE:
            return V851_CONTROL_COMMAND_CLIMATE_ADDR;
        case V851_TLV_STRUCT_HUMIDIFIER:
            return V851_CONTROL_COMMAND_HUMIDIFIER_ADDR;
        case V851_TLV_STRUCT_INLET_FAN:
            return V851_CONTROL_COMMAND_INLET_FAN_ADDR;
        default:
            return 0UL;
    }
}

static uint8_t V851ControlInfoCommandWords(uint8_t struct_type)
{
    switch(struct_type)
    {
        case V851_TLV_STRUCT_EXHAUST:
        case V851_TLV_STRUCT_UVB:
        case V851_TLV_STRUCT_HUMIDIFIER:
            return 3U;
        case V851_TLV_STRUCT_LIGHT:
        case V851_TLV_STRUCT_CLIMATE:
        case V851_TLV_STRUCT_INLET_FAN:
            return 2U;
        case V851_TLV_STRUCT_ANION:
        case V851_TLV_STRUCT_PLASMA:
            return 1U;
        default:
            return 0U;
    }
}

static uint32_t V851ControlInfoReportAddress(uint8_t struct_type)
{
    switch(struct_type)
    {
        case V851_TLV_STRUCT_ENVIRONMENT:
            return V851_CONTROL_REPORT_ENVIRONMENT_ADDR;
        case V851_TLV_STRUCT_EXHAUST:
            return V851_CONTROL_REPORT_EXHAUST_ADDR;
        case V851_TLV_STRUCT_LIGHT:
            return V851_CONTROL_REPORT_LIGHT_ADDR;
        case V851_TLV_STRUCT_UVB:
            return V851_CONTROL_REPORT_UVB_ADDR;
        case V851_TLV_STRUCT_ANION:
            return V851_CONTROL_REPORT_ANION_ADDR;
        case V851_TLV_STRUCT_PLASMA:
            return V851_CONTROL_REPORT_PLASMA_ADDR;
        case V851_TLV_STRUCT_CLIMATE:
            return V851_CONTROL_REPORT_CLIMATE_ADDR;
        case V851_TLV_STRUCT_HUMIDIFIER:
            return V851_CONTROL_REPORT_HUMIDIFIER_ADDR;
        case V851_TLV_STRUCT_INLET_FAN:
            return V851_CONTROL_REPORT_INLET_FAN_ADDR;
        case V851_TLV_STRUCT_FILTER:
            return V851_CONTROL_REPORT_FILTER_ADDR;
        case V851_TLV_STRUCT_SETTINGS:
            return V851_CONTROL_REPORT_SETTINGS_ADDR;
        default:
            return 0UL;
    }
}

static uint8_t V851ControlInfoReportWords(uint8_t struct_type)
{
    switch(struct_type)
    {
        case V851_TLV_STRUCT_SETTINGS:
            return 7U;
        case V851_TLV_STRUCT_ENVIRONMENT:
            return 3U;
        case V851_TLV_STRUCT_HUMIDIFIER:
            return 5U;
        case V851_TLV_STRUCT_EXHAUST:
        case V851_TLV_STRUCT_UVB:
        case V851_TLV_STRUCT_CLIMATE:
            return 4U;
        case V851_TLV_STRUCT_LIGHT:
        case V851_TLV_STRUCT_INLET_FAN:
        case V851_TLV_STRUCT_FILTER:
            return 3U;
        case V851_TLV_STRUCT_ANION:
        case V851_TLV_STRUCT_PLASMA:
            return 2U;
        default:
            return 0U;
    }
}

static uint8_t V851ControlInfoReadHalfHours(const uint8_t *value,
                                            uint16_t length,
                                            uint16_t *half_hours)
{
    uint16_t integer_hours;
    uint8_t index;

    if((value == NULL) || (half_hours == NULL) || (length != 8U))
    {
        return 0U;
    }
    if((value[0] == 0x3FU) && (value[1] == 0xE0U))
    {
        for(index = 2U; index < 8U; ++index)
        {
            if(value[index] != 0U)
            {
                return 0U;
            }
        }
        *half_hours = 1U;
        return 1U;
    }
    if((V851TlvReadBinary64Uint16(value, length, &integer_hours) == 0U) ||
       (integer_hours > 32767U))
    {
        return 0U;
    }
    *half_hours = (uint16_t)(integer_hours * 2U);
    return 1U;
}

static uint8_t V851ControlInfoHoursToCode(uint8_t hours_type,
                                          const uint8_t *value,
                                          uint16_t length,
                                          uint16_t *code_value)
{
    uint16_t half_hours;

    if(V851ControlInfoReadHalfHours(value, length, &half_hours) == 0U)
    {
        return 0U;
    }
    switch(hours_type)
    {
        case V851_CONTROL_HOURS_EXHAUST:
            switch(half_hours)
            {
                case 1U:  *code_value = 1U; return 1U;
                case 2U:  *code_value = 2U; return 1U;
                case 4U:  *code_value = 3U; return 1U;
                case 8U:  *code_value = 4U; return 1U;
                case 16U: *code_value = 5U; return 1U;
                default: return 0U;
            }
        case V851_CONTROL_HOURS_HUMI_INTERVAL:
            switch(half_hours)
            {
                case 4U:  *code_value = 1U; return 1U;
                case 8U:  *code_value = 2U; return 1U;
                case 16U: *code_value = 3U; return 1U;
                case 24U: *code_value = 4U; return 1U;
                default: return 0U;
            }
        case V851_CONTROL_HOURS_HUMI_RUNNING:
            switch(half_hours)
            {
                case 1U: *code_value = 1U; return 1U;
                case 2U: *code_value = 2U; return 1U;
                case 4U: *code_value = 3U; return 1U;
                default: return 0U;
            }
        default:
            return 0U;
    }
}

static uint8_t V851ControlInfoWriteHours(uint8_t *buffer,
                                         uint16_t capacity,
                                         uint16_t *offset,
                                         uint8_t tag,
                                         uint8_t hours_type,
                                         uint16_t code_value)
{
    uint8_t encoded[8];
    uint16_t half_hours;

    half_hours = 0U;
    switch(hours_type)
    {
        case V851_CONTROL_HOURS_EXHAUST:
            switch(code_value)
            {
                case 1U: half_hours = 1U; break;
                case 2U: half_hours = 2U; break;
                case 3U: half_hours = 4U; break;
                case 4U: half_hours = 8U; break;
                case 5U: half_hours = 16U; break;
                default: return 0U;
            }
            break;
        case V851_CONTROL_HOURS_HUMI_INTERVAL:
            switch(code_value)
            {
                case 1U: half_hours = 4U; break;
                case 2U: half_hours = 8U; break;
                case 3U: half_hours = 16U; break;
                case 4U: half_hours = 24U; break;
                default: return 0U;
            }
            break;
        case V851_CONTROL_HOURS_HUMI_RUNNING:
            switch(code_value)
            {
                case 1U: half_hours = 1U; break;
                case 2U: half_hours = 2U; break;
                case 3U: half_hours = 4U; break;
                default: return 0U;
            }
            break;
        default:
            return 0U;
    }

    if(half_hours == 1U)
    {
        encoded[0] = 0x3FU;
        encoded[1] = 0xE0U;
        memset(&encoded[2], 0, 6U);
        return V851TlvWriteBytes(buffer, capacity, offset, tag, encoded, 8U);
    }
    return V851TlvWriteBinary64Uint16(buffer, capacity, offset, tag,
                                      (uint16_t)(half_hours / 2U));
}

static uint8_t V851ControlInfoMapWritableField(uint8_t struct_type,
                                               const V851TlvField *field,
                                               uint8_t *mapped_bit,
                                               uint16_t *mapped_value)
{
    uint16_t value;

    *mapped_bit = 0U;
    *mapped_value = 0U;
    switch(struct_type)
    {
        case V851_TLV_STRUCT_EXHAUST:
            if(field->tag == V851_TLV_TAG_EXH_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_EXH_SPEED_LEVEL)
            {
                if((field->length != 1U) || (field->value[0] < 1U) ||
                   (field->value[0] > 6U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_EXH_INTERVAL_HOURS)
            {
                if(V851ControlInfoHoursToCode(V851_CONTROL_HOURS_EXHAUST,
                                               field->value, field->length,
                                               mapped_value) == 0U) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_TERTIARY;
            }
            else if(field->tag == V851_TLV_TAG_EXH_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_LIGHT:
            if(field->tag == V851_TLV_TAG_LIGHT_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_LIGHT_BRIGHTNESS)
            {
                if((field->length != 1U) || (field->value[0] < 1U) ||
                   (field->value[0] > 4U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_LIGHT_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_UVB:
            if(field->tag == V851_TLV_TAG_UVB_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_UVB_LEVEL)
            {
                if((field->length != 1U) || (field->value[0] < 1U) ||
                   (field->value[0] > 4U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_UVB_DAILY_HOURS)
            {
                if(field->length != 1U) return 0U;
                switch(field->value[0])
                {
                    case 2U: value = 1U; break;
                    case 4U: value = 2U; break;
                    case 6U: value = 3U; break;
                    case 8U: value = 4U; break;
                    default: return 0U;
                }
                *mapped_bit = V851_CONTROL_MAPPED_TERTIARY;
                *mapped_value = value;
            }
            else if(field->tag == V851_TLV_TAG_UVB_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_ANION:
        case V851_TLV_STRUCT_PLASMA:
            if(field->tag == 0x01U)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == 0x02U)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_CLIMATE:
            if(field->tag == V851_TLV_TAG_CLIMATE_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_CLIMATE_TARGET)
            {
                if((V851TlvReadBinary64Uint16(field->value, field->length,
                                               &value) == 0U) ||
                   (value < 20U) || (value > 35U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = value;
            }
            else if(field->tag == V851_TLV_TAG_CLIMATE_CTRL_STATUS)
            {
                if((field->length != 1U) || (field->value[0] > 4U)) return 0U;
            }
            else if(field->tag == V851_TLV_TAG_CLIMATE_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_HUMIDIFIER:
            if(field->tag == V851_TLV_TAG_HUMI_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_HUMI_INTERVAL_HOURS)
            {
                if(V851ControlInfoHoursToCode(V851_CONTROL_HOURS_HUMI_INTERVAL,
                                               field->value, field->length,
                                               mapped_value) == 0U) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
            }
            else if(field->tag == V851_TLV_TAG_HUMI_RUNNING_HOURS)
            {
                if(V851ControlInfoHoursToCode(V851_CONTROL_HOURS_HUMI_RUNNING,
                                               field->value, field->length,
                                               mapped_value) == 0U) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_TERTIARY;
            }
            else if(field->tag == V851_TLV_TAG_HUMI_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            else if(field->tag == V851_TLV_TAG_HUMI_LIQUID_STATUS)
            {
                if((field->length != 1U) || (field->value[0] > 3U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_INLET_FAN:
            if(field->tag == V851_TLV_TAG_INLET_ENABLED)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_ENABLED;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_INLET_SPEED_LEVEL)
            {
                if((field->length != 1U) || (field->value[0] < 1U) ||
                   (field->value[0] > 4U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = field->value[0];
            }
            else if(field->tag == V851_TLV_TAG_INLET_RUNNING)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            break;

        case V851_TLV_STRUCT_INDICATOR_LEDS:
            if((field->tag == V851_TLV_TAG_MIC_LED) ||
               (field->tag == V851_TLV_TAG_CAMERA_LED))
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
                *mapped_bit = (field->tag == V851_TLV_TAG_MIC_LED) ?
                    V851_CONTROL_MAPPED_ENABLED : V851_CONTROL_MAPPED_SECONDARY;
                *mapped_value = field->value[0];
            }
            break;

        case V851_TLV_STRUCT_FILTER:
            if(field->tag == V851_TLV_TAG_FILTER_LIFE_PERCENT)
            {
                if((field->length != 1U) || (field->value[0] > 100U)) return 0U;
            }
            else if(field->tag == V851_TLV_TAG_FILTER_NEED_REPLACE)
            {
                if((field->length != 1U) || (field->value[0] > 1U)) return 0U;
            }
            else if(field->tag == V851_TLV_TAG_FILTER_PERIOD_MONTHS)
            {
                if((field->length != 1U) || (field->value[0] < 1U) ||
                   (field->value[0] > 3U)) return 0U;
                *mapped_bit = V851_CONTROL_MAPPED_TERTIARY;
                *mapped_value = field->value[0];
            }
            break;

        default:
            return 0U;
    }
    return 1U;
}

/* The screen resource banks use 1=Chinese, 2=Japanese, 3=Korean, 4=English. */
static const char code v851_settings_languages[4][5] = {
    {'z','h','-','C','N'}, {'j','a','-','J','P'},
    {'k','o','-','K','R'}, {'e','n','-','U','S'}
};

/* Values use native screen codes: unit 1/2, timeout 1/2/3, mode 1/2. */
static uint8_t V851SettingsParse(const uint8_t *bytes, uint16_t length,
                                  uint8_t *values, uint8_t *mask)
{
    V851TlvFieldCursor cursor, nested_cursor;
    V851TlvField field, nested;
    V851TlvIterResult result, nested_result;
    uint8_t index, value, bit_mask;

    *mask = 0U;
    V851TlvFieldCursorInit(&cursor, bytes, length);
    while((result = V851TlvFieldNext(&cursor, &field)) == V851_TLV_ITER_FIELD)
    {
        if(field.tag == V851_TLV_TAG_DISPLAY)
        {
            if((*mask & 0x80U) != 0U) return 0U;
            *mask |= 0x80U;
            V851TlvFieldCursorInit(&nested_cursor, field.value, field.length);
            while((nested_result = V851TlvFieldNext(&nested_cursor, &nested)) ==
                  V851_TLV_ITER_FIELD)
            {
                index = nested.tag;
                if((index < 1U) || (index > 3U)) continue;
                if(nested.length != 1U) return 0U;
                value = nested.value[0];
                if(index == V851_TLV_TAG_DISP_BRIGHTNESS)
                {
                    if(value > 100U) return 0U;
                }
                else if(index == V851_TLV_TAG_DISP_SCREEN_TIMEOUT)
                {
                    if((value != 5U) && (value != 10U) && (value != 15U)) return 0U;
                    value /= 5U;
                }
                else
                {
                    if(value > 1U) return 0U;
                    ++value;
                }
                bit_mask = (uint8_t)(1U << index);
                if((*mask & bit_mask) != 0U) return 0U;
                *mask |= bit_mask;
                values[index] = value;
            }
            if(nested_result != V851_TLV_ITER_END) return 0U;
            continue;
        }
        if(field.tag == V851_TLV_TAG_LANGUAGE)
        {
            if(field.length != 5U) return 0U;
            for(value = 0U; value < 4U; ++value)
            {
                if(memcmp(field.value, v851_settings_languages[value], 5U) == 0) break;
            }
            if(value == 4U) return 0U;
            ++value;
            index = 5U;
        }
        else if((field.tag == V851_TLV_TAG_TEMP_UNIT) ||
                (field.tag == V851_TLV_TAG_VOLUME_PERCENT) ||
                (field.tag == V851_TLV_TAG_LOCAL_PASSWORD))
        {
            if(field.length != 1U) return 0U;
            value = field.value[0];
            if(field.tag == V851_TLV_TAG_TEMP_UNIT)
            {
                if((value != 'C') && (value != 'F')) return 0U;
                value = (value == 'C') ? 1U : 2U;
                index = 0U;
            }
            else if(field.tag == V851_TLV_TAG_VOLUME_PERCENT)
            {
                if(value > 100U) return 0U;
                index = 4U;
            }
            else
            {
                if(value > 1U) return 0U;
                index = 6U;
            }
        }
        else continue;
        bit_mask = (uint8_t)(1U << index);
        if((*mask & bit_mask) != 0U) return 0U;
        *mask |= bit_mask;
        values[index] = value;
    }
    return (uint8_t)(result == V851_TLV_ITER_END);
}

static uint8_t V851SettingsApply(const uint8_t *bytes, uint16_t length)
{
    uint8_t values[7], mask;

    values[1] = G_Device_Ctrl.Cfg.ligth_value;
    values[2] = (uint8_t)G_Device_Ctrl.Cfg.off_display_time_min;
    values[3] = (uint8_t)G_Device_Ctrl.Cfg.screen_mode;
    if(V851SettingsParse(bytes, length, values, &mask) == 0U) return 0U;
    if((mask & 0x01U) != 0U) Set_Sys_Temperature_Unit(values[0]);
    if((mask & 0x0EU) != 0U)
        Set_Sys_Display(values[1], (uint8_t)(values[2] * 5U), values[3]);
    if((mask & 0x10U) != 0U) Set_Sys_Volume(values[4]);
    if((mask & 0x20U) != 0U) Set_Sys_Language(values[5]);
    if((mask & 0x40U) != 0U) Set_Sys_Local_Password_Enabled(values[6]);
    return (uint8_t)((mask & 0x7FU) != 0U);
}

uint8_t V851ControlInfoValidateSegment(uint8_t struct_type,
                                       const uint8_t *field_bytes,
                                       uint16_t length)
{
    V851TlvFieldCursor cursor;
    V851TlvField field;
    V851TlvIterResult result;
    uint8_t mapped_mask;
    uint8_t mapped_bit;
    uint16_t mapped_value;
    uint8_t settings[7];

    if(struct_type == V851_TLV_STRUCT_SETTINGS)
    {
        return V851SettingsParse(field_bytes, length, settings, &mapped_mask);
    }

    if((field_bytes == NULL) ||
       ((V851ControlInfoIndex(struct_type) == 0xFFU) &&
        (struct_type != V851_TLV_STRUCT_INDICATOR_LEDS)))
    {
        return 0U;
    }
    mapped_mask = 0U;
    V851TlvFieldCursorInit(&cursor, field_bytes, length);
    for(;;)
    {
        result = V851TlvFieldNext(&cursor, &field);
        if(result == V851_TLV_ITER_END)
        {
            return 1U;
        }
        if((result != V851_TLV_ITER_FIELD) ||
           (V851ControlInfoMapWritableField(struct_type, &field,
                                             &mapped_bit,
                                             &mapped_value) == 0U))
        {
            return 0U;
        }
        if(mapped_bit != 0U)
        {
            if((mapped_mask & mapped_bit) != 0U)
            {
                return 0U;
            }
            mapped_mask |= mapped_bit;
        }
    }
}

static void V851ControlInfoApplySwitch(uint8_t struct_type,
                                       uint16_t enabled,
                                       const uint8_t *record)
{
    uint16_t setting;

    if(record == NULL)
    {
        return;
    }

    switch(struct_type)
    {
        case V851_TLV_STRUCT_EXHAUST:
            if(enabled != 0U) Exhaust_On();
            else Exhaust_Off(0U);
            break;

        case V851_TLV_STRUCT_LIGHT:
            setting = V851ControlInfoReadBe16(&record[2]);
            if(enabled != 0U) Light_On(setting);
            else Light_Off();
            break;

        case V851_TLV_STRUCT_UVB:
            setting = V851ControlInfoReadBe16(&record[2]);
            if(enabled != 0U) UVB_On(setting);
            else UVB_Off(0U);
            break;

        case V851_TLV_STRUCT_ANION:
            if(enabled != 0U) Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 1U);
            else Dev_Switch_Ctrl(&G_Device_Ctrl.Anion.enable, ANION_CMDWORD, 0U);
            break;

        case V851_TLV_STRUCT_PLASMA:
            if(enabled != 0U) Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 1U);
            else Dev_Switch_Ctrl(&G_Device_Ctrl.Plasma.enable, PLASMA_CMDWORD, 0U);
            break;

        case V851_TLV_STRUCT_CLIMATE:
            setting = V851ControlInfoReadBe16(&record[2]);
            if(enabled != 0U) Heater_On((int16_t)setting);
            else Heater_Off();
            break;

        case V851_TLV_STRUCT_HUMIDIFIER:
            if(enabled != 0U) Humidifier_On();
            else Humidifier_Off(0U);
            break;

        case V851_TLV_STRUCT_INLET_FAN:
            setting = V851ControlInfoReadBe16(&record[2]);
            if(enabled != 0U) InWind_On(setting);
            else InWind_Off();
            break;

        default:
            break;
    }
}

uint8_t V851ControlInfoApplySegment(uint8_t struct_type,
                                    const uint8_t *field_bytes,
                                    uint16_t length)
{
    V851TlvFieldCursor cursor;
    V851TlvField field;
    uint8_t record[V851_CONTROL_COMMAND_MAX_BYTES];
    uint8_t command_words;
    uint8_t changed;
    uint8_t mapped_mask;
    uint8_t mapped_bit;
    uint8_t index;
    uint16_t mapped_value;
    uint16_t enabled;
    uint16_t secondary;
    uint16_t tertiary;
    uint32_t address;

    if(struct_type == V851_TLV_STRUCT_SETTINGS)
    {
        return V851SettingsApply(field_bytes, length);
    }

    if(struct_type == V851_TLV_STRUCT_FILTER)
    {
        if(V851ControlInfoValidateSegment(struct_type, field_bytes, length) == 0U)
        {
            return 0U;
        }
        V851TlvFieldCursorInit(&cursor, field_bytes, length);
        while(V851TlvFieldNext(&cursor, &field) == V851_TLV_ITER_FIELD)
        {
            /* Life and replacement flags are device state, not controls. */
            if(field.tag == V851_TLV_TAG_FILTER_PERIOD_MONTHS)
            {
                Reset_Filter(field.value[0]);
                return 1U;
            }
        }
        return 0U;
    }

    if(struct_type == V851_TLV_STRUCT_INDICATOR_LEDS)
    {
        if(V851ControlInfoValidateSegment(struct_type, field_bytes, length) == 0U)
        {
            return 0U;
        }
        changed = 0U;
        V851TlvFieldCursorInit(&cursor, field_bytes, length);
        while(V851TlvFieldNext(&cursor, &field) == V851_TLV_ITER_FIELD)
        {
            /* Only explicitly supplied fields drive a switch; no defaults. */
            if(field.tag == V851_TLV_TAG_MIC_LED)
            {
                Dev_Switch_Ctrl(&G_Device_Ctrl.MicLed.enable,
                                MIC_LED_CMDWORD, field.value[0]);
                changed = 1U;
            }
            else if(field.tag == V851_TLV_TAG_CAMERA_LED)
            {
                Dev_Switch_Ctrl(&G_Device_Ctrl.CameraLed.enable,
                                CAMERA_LED_CMDWORD, field.value[0]);
                changed = 1U;
            }
        }
        return changed;
    }

    index = V851ControlInfoIndex(struct_type);
    address = V851ControlInfoCommandAddress(struct_type);
    command_words = V851ControlInfoCommandWords(struct_type);
    if((index == 0xFFU) || (field_bytes == NULL) ||
       (address == 0UL) || (command_words == 0U))
    {
        return 0U;
    }

    read_dgus_vp(address, record, command_words);
    changed = 0U;
    mapped_mask = 0U;
    enabled = 0U;
    secondary = 0U;
    tertiary = 0U;
    V851TlvFieldCursorInit(&cursor, field_bytes, length);
    while(V851TlvFieldNext(&cursor, &field) == V851_TLV_ITER_FIELD)
    {
        if((V851ControlInfoMapWritableField(struct_type, &field,
                                             &mapped_bit,
                                             &mapped_value) != 0U) &&
           (mapped_bit != 0U))
        {
            if(mapped_bit == V851_CONTROL_MAPPED_ENABLED)
            {
                V851ControlInfoWriteBe16(&record[0], mapped_value);
                enabled = mapped_value;
                mapped_mask |= T5L_STC_MAPPED_FIELD_ENABLED;
            }
            else if(mapped_bit == V851_CONTROL_MAPPED_SECONDARY)
            {
                V851ControlInfoWriteBe16(&record[2], mapped_value);
                secondary = mapped_value;
                mapped_mask |= T5L_STC_MAPPED_FIELD_SECONDARY;
            }
            else
            {
                V851ControlInfoWriteBe16(&record[4], mapped_value);
                tertiary = mapped_value;
                mapped_mask |= T5L_STC_MAPPED_FIELD_TERTIARY;
            }
            changed = 1U;
        }
    }

    if(changed != 0U)
    {
        write_dgus_vp(address+1, (uint8_t*)&record[2], command_words-1);
        // (void)T5lStcSyncMappedControl((T5lStcMappedControl)index,
        //                               mapped_mask, enabled, secondary,
        //                               tertiary);
        if((mapped_mask & T5L_STC_MAPPED_FIELD_ENABLED) != 0U)
        {
            V851ControlInfoApplySwitch(struct_type, enabled, record);
        }
    }
    return changed;
}

static uint8_t V851ControlInfoBuildU8(uint8_t *field_buffer,
                                      uint16_t capacity,
                                      uint16_t *offset,
                                      uint8_t tag,
                                      uint16_t value,
                                      uint16_t minimum,
                                      uint16_t maximum)
{
    if((value < minimum) || (value > maximum) || (value > 0xFFU))
    {
        return 0U;
    }
    return V851TlvWriteU8(field_buffer, capacity, offset, tag,
                           (uint8_t)value);
}

static uint16_t V851SettingsBuildFields(const uint8_t *record,
                                        uint8_t *buffer, uint16_t capacity)
{
    uint8_t display[12];
    uint16_t offset, display_length, value;

    offset = display_length = 0U;
    value = V851ControlInfoReadBe16(record);
    if((value < 1U) || (value > 2U)) return 0U;
    if(V851TlvWriteU8(buffer, capacity, &offset, V851_TLV_TAG_TEMP_UNIT,
                        (value == 1U) ? 'C' : 'F') == 0U) return 0U;
    if(V851ControlInfoBuildU8(display, sizeof(display), &display_length,
           V851_TLV_TAG_DISP_BRIGHTNESS,
           V851ControlInfoReadBe16(record + 2U), 0U, 100U) == 0U) return 0U;
    value = V851ControlInfoReadBe16(record + 4U);
    if((value < 1U) || (value > 3U)) return 0U;
    if(V851TlvWriteU8(display, sizeof(display), &display_length,
           V851_TLV_TAG_DISP_SCREEN_TIMEOUT, (uint8_t)(value * 5U)) == 0U) return 0U;
    value = V851ControlInfoReadBe16(record + 6U);
    if((value < 1U) || (value > 3U)) return 0U;
    /* Local always-on mode (3) has no wire enum; omit only that field. */
    if((value != 3U) &&
       (V851TlvWriteU8(display, sizeof(display), &display_length,
           V851_TLV_TAG_DISP_SCREEN_MODE, (uint8_t)(value - 1U)) == 0U)) return 0U;
    if(V851TlvWriteBytes(buffer, capacity, &offset, V851_TLV_TAG_DISPLAY,
                           display, display_length) == 0U) return 0U;
    if(V851ControlInfoBuildU8(buffer, capacity, &offset,
           V851_TLV_TAG_VOLUME_PERCENT,
           V851ControlInfoReadBe16(record + 8U), 0U, 100U) == 0U) return 0U;
    value = V851ControlInfoReadBe16(record + 10U);
    if((value < 1U) || (value > 4U)) return 0U;
    if(V851TlvWriteBytes(buffer, capacity, &offset, V851_TLV_TAG_LANGUAGE,
           (const uint8_t *)v851_settings_languages[value - 1U], 5U) == 0U) return 0U;
    if(V851ControlInfoBuildU8(buffer, capacity, &offset,
           V851_TLV_TAG_LOCAL_PASSWORD,
           V851ControlInfoReadBe16(record + 12U), 0U, 1U) == 0U) return 0U;
    return offset;
}

/* 将带一位小数的有符号温度转换为IEEE-754 binary64，避免依赖C51的
 * 32位native float/double布局。 */
static uint8_t V851ControlInfoWriteTenths(uint8_t *buffer,
                                          uint16_t capacity,
                                          uint16_t *offset,
                                          uint8_t tag,
                                          int16_t tenths)
{
    uint8_t encoded[8];
    uint8_t bit_index;
    uint8_t mantissa_bit;
    uint8_t negative;
    uint16_t denominator;
    uint16_t magnitude;
    uint16_t remainder;
    uint16_t rounded_remainder;
    int16_t exponent;
    uint32_t high_word;
    uint32_t low_word;

    high_word = 0UL;
    low_word = 0UL;
    if(tenths != 0)
    {
        negative = (tenths < 0) ? 1U : 0U;
        magnitude = negative ? (uint16_t)(-(int32_t)tenths) :
                               (uint16_t)tenths;
        denominator = 10U;
        exponent = 0;
        if(magnitude >= denominator)
        {
            while(((uint32_t)denominator << 1U) <= magnitude)
            {
                denominator = (uint16_t)(denominator << 1U);
                ++exponent;
            }
            remainder = (uint16_t)(magnitude - denominator);
        }
        else
        {
            remainder = (uint16_t)(magnitude << 1U);
            exponent = -1;
            while(remainder < 10U)
            {
                remainder = (uint16_t)(remainder << 1U);
                --exponent;
            }
            remainder = (uint16_t)(remainder - 10U);
            denominator = 10U;
        }

        high_word = (uint32_t)(1023 + exponent) << 20;
        if(negative != 0U)
        {
            high_word |= 0x80000000UL;
        }
        for(bit_index = 0U; bit_index < 52U; ++bit_index)
        {
            remainder = (uint16_t)(remainder << 1U);
            if(remainder >= denominator)
            {
                remainder = (uint16_t)(remainder - denominator);
                mantissa_bit = (uint8_t)(51U - bit_index);
                if(mantissa_bit >= 32U)
                {
                    high_word |= (uint32_t)1UL << (mantissa_bit - 32U);
                }
                else
                {
                    low_word |= (uint32_t)1UL << mantissa_bit;
                }
            }
        }

        /* IEEE-754 round-to-nearest, ties-to-even. */
        rounded_remainder = (uint16_t)(remainder << 1U);
        if((rounded_remainder > denominator) ||
           ((rounded_remainder == denominator) &&
            ((low_word & 1UL) != 0UL)))
        {
            if(low_word == 0xFFFFFFFFUL)
            {
                low_word = 0UL;
                ++high_word;
            }
            else
            {
                ++low_word;
            }
        }
    }

    encoded[0] = (uint8_t)(high_word >> 24);
    encoded[1] = (uint8_t)(high_word >> 16);
    encoded[2] = (uint8_t)(high_word >> 8);
    encoded[3] = (uint8_t)high_word;
    encoded[4] = (uint8_t)(low_word >> 24);
    encoded[5] = (uint8_t)(low_word >> 16);
    encoded[6] = (uint8_t)(low_word >> 8);
    encoded[7] = (uint8_t)low_word;
    return V851TlvWriteBytes(buffer, capacity, offset, tag, encoded, 8U);
}

uint16_t V851ControlInfoBuildFields(uint8_t struct_type,
                                    uint8_t *field_buffer,
                                    uint16_t capacity)
{
    uint8_t record[V851_CONTROL_REPORT_MAX_BYTES];
    uint8_t words;
    uint16_t offset;
    uint16_t value;
    uint32_t address;

    if(field_buffer == NULL)
    {
        return 0U;
    }
    if(struct_type == V851_TLV_STRUCT_ENVIRONMENT)
    {
        /* 0x3010占两个word保存温度float，0x3012保存湿度u16。 */
        read_dgus_vp(V851_CONTROL_REPORT_ENVIRONMENT_ADDR, record, 3U);
        value = V851ControlInfoReadBe16(&record[4]);
        offset = 0U;
        if((V851ControlInfoWriteTenths(
                field_buffer, capacity, &offset, V851_TLV_TAG_TEMPERATURE,
                G_Device_Ctrl.environment.temperaturex10) == 0U) ||
           (V851TlvWriteBinary64Uint16(
                field_buffer, capacity, &offset, V851_TLV_TAG_HUMIDITY,
                value) == 0U))
        {
            return 0U;
        }
        return offset;
    }

    address = V851ControlInfoReportAddress(struct_type);
    words = V851ControlInfoReportWords(struct_type);
    if((address == 0UL) || (words == 0U))
    {
        return 0U;
    }
    read_dgus_vp(address, record, words);
    offset = 0U;
    if(struct_type == V851_TLV_STRUCT_SETTINGS)
    {
        return V851SettingsBuildFields(record, field_buffer, capacity);
    }

#define V851_BUILD_U8(word_index, tag_value, minimum_value, maximum_value) \
    value = V851ControlInfoReadBe16(&record[(word_index) * 2U]); \
    if(V851ControlInfoBuildU8(field_buffer, capacity, &offset, (tag_value), \
                              value, (minimum_value), (maximum_value)) == 0U) \
    { return 0U; }

    switch(struct_type)
    {
        case V851_TLV_STRUCT_EXHAUST:
            V851_BUILD_U8(0U, V851_TLV_TAG_EXH_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_EXH_SPEED_LEVEL, 1U, 6U);
            value = V851ControlInfoReadBe16(&record[4]);
            if(V851ControlInfoWriteHours(field_buffer, capacity, &offset,
                                          V851_TLV_TAG_EXH_INTERVAL_HOURS,
                                          V851_CONTROL_HOURS_EXHAUST,
                                          value) == 0U) return 0U;
            V851_BUILD_U8(3U, V851_TLV_TAG_EXH_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_LIGHT:
            V851_BUILD_U8(0U, V851_TLV_TAG_LIGHT_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_LIGHT_BRIGHTNESS, 1U, 4U);
            V851_BUILD_U8(2U, V851_TLV_TAG_LIGHT_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_UVB:
            V851_BUILD_U8(0U, V851_TLV_TAG_UVB_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_UVB_LEVEL, 1U, 4U);
            value = V851ControlInfoReadBe16(&record[4]);
            if((value < 1U) || (value > 4U) ||
               (V851TlvWriteU8(field_buffer, capacity, &offset,
                                V851_TLV_TAG_UVB_DAILY_HOURS,
                                (uint8_t)(value * 2U)) == 0U)) return 0U;
            V851_BUILD_U8(3U, V851_TLV_TAG_UVB_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_ANION:
            V851_BUILD_U8(0U, V851_TLV_TAG_ANION_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_ANION_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_PLASMA:
            V851_BUILD_U8(0U, V851_TLV_TAG_PLASMA_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_PLASMA_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_CLIMATE:
            V851_BUILD_U8(0U, V851_TLV_TAG_CLIMATE_ENABLED, 0U, 1U);
            value = V851ControlInfoReadBe16(&record[2]);
            if((value < 20U) || (value > 35U) ||
               (V851TlvWriteBinary64Uint16(field_buffer, capacity, &offset,
                                            V851_TLV_TAG_CLIMATE_TARGET,
                                            value) == 0U)) return 0U;
            V851_BUILD_U8(2U, V851_TLV_TAG_CLIMATE_CTRL_STATUS, 0U, 4U);
            V851_BUILD_U8(3U, V851_TLV_TAG_CLIMATE_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_HUMIDIFIER:
            V851_BUILD_U8(0U, V851_TLV_TAG_HUMI_ENABLED, 0U, 1U);
            value = V851ControlInfoReadBe16(&record[2]);
            if(V851ControlInfoWriteHours(field_buffer, capacity, &offset,
                                          V851_TLV_TAG_HUMI_INTERVAL_HOURS,
                                          V851_CONTROL_HOURS_HUMI_INTERVAL,
                                          value) == 0U) return 0U;
            value = V851ControlInfoReadBe16(&record[4]);
            if(V851ControlInfoWriteHours(field_buffer, capacity, &offset,
                                          V851_TLV_TAG_HUMI_RUNNING_HOURS,
                                          V851_CONTROL_HOURS_HUMI_RUNNING,
                                          value) == 0U) return 0U;
            V851_BUILD_U8(3U, V851_TLV_TAG_HUMI_RUNNING, 0U, 1U);
            V851_BUILD_U8(4U, V851_TLV_TAG_HUMI_LIQUID_STATUS, 0U, 3U);
            break;

        case V851_TLV_STRUCT_INLET_FAN:
            V851_BUILD_U8(0U, V851_TLV_TAG_INLET_ENABLED, 0U, 1U);
            V851_BUILD_U8(1U, V851_TLV_TAG_INLET_SPEED_LEVEL, 1U, 4U);
            V851_BUILD_U8(2U, V851_TLV_TAG_INLET_RUNNING, 0U, 1U);
            break;

        case V851_TLV_STRUCT_FILTER:
            V851_BUILD_U8(0U, V851_TLV_TAG_FILTER_LIFE_PERCENT, 0U, 100U);
            V851_BUILD_U8(1U, V851_TLV_TAG_FILTER_NEED_REPLACE, 0U, 1U);
            V851_BUILD_U8(2U, V851_TLV_TAG_FILTER_PERIOD_MONTHS, 1U, 3U);
            break;

        default:
            return 0U;
    }
#undef V851_BUILD_U8
    return offset;
}

uint16_t V851ControlInfoScanChanged(void)
{
    uint8_t record[V851_CONTROL_REPORT_MAX_BYTES];
    uint8_t index;
    uint8_t bytes;
    uint8_t words;
    uint8_t struct_type;
    uint16_t valid_bit;
    uint16_t changed_mask;

    changed_mask = 0U;
    for(index = 0U; index < V851_CONTROL_COUNT; ++index)
    {
        struct_type = V851ControlInfoReportStructType(index);
        words = V851ControlInfoReportWords(struct_type);
        bytes = (uint8_t)(words * 2U);
        read_dgus_vp(V851ControlInfoReportAddress(struct_type), record, words);
        valid_bit = (uint16_t)1U << index;
        if((v851_control_report_shadow_valid_mask & valid_bit) == 0U)
        {
            memcpy(v851_control_report_shadow[index], record, bytes);
            v851_control_report_shadow_valid_mask |= valid_bit;
        }
        else if(memcmp(record, v851_control_report_shadow[index], bytes) != 0)
        {
            changed_mask |= valid_bit;
            memcpy(v851_control_report_shadow[index], record, bytes);
        }
    }
    return changed_mask;
}

#endif /* v851PROTOCOL_ENABLED */
