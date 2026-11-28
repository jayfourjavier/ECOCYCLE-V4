
#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include <Arduino.h>

/* ----------------- MACHINE STATE ------------------------- */

enum class MachineState : uint8_t {
    IDLE,
    PROCESSING_BATCH,
    ERROR
};

/* ----------------- IDLE STATE ------------------------- */

enum class IdleState : uint8_t {
    CHECKING_FOOD_COVER_OPENING_AND_CLOSING,
    CHECKING_SOIL_COVER_OPENING_AND_CLOSING,
    GETTING_FOOD_LEVEL,
    GETTING_SOIL_LEVEL,
    START_PROCESSING_BATCH
};

/* ----------------- BATCH PROCESSING STATE ------------------------- */

enum class BatchProcessingState : uint8_t {
    CLOSING_GATE,
    ADDING_FOOD,
    ADDING_SOIL,
    MIXING,
    DATA_ACQUISITION,
    DATA_UPLOADING,
    RESET_BATCH_PROCESSING_FLAGS
};

/* ----------------- FOOD ADDITION STATE ------------------------- */

enum class AddingFoodState : uint8_t {
    GRINDING,
    GETTING_FOOD_WEIGHT,
    SAVING_FOOD_WEIGHT,
    RESET_ADDING_FOOD_FLAGS
};

/* ----------------- SOIL ADDITION STATE ------------------------- */

enum class AddingSoilState : uint8_t {
    DISPENSING_SOIL,
    GETTING_SOIL_WEIGHT,
    SAVING_SOIL_WEIGHT,
    RESET_ADDING_SOIL_FLAGS
};

/* ----------------- DATA ACQUISITION STATE ------------------------- */

enum class DataAcquisitionState : uint8_t {
    MOVE_MIXER_TO_HOME,
    LOWERING_SENSOR_PROBE,
    GET_TEMPERATURE,
    GET_SOIL,
    RAISING_SENSOR_PROBE,
    RESET_DATA_ACQUISITION_FLAGS
};

/* ----------------- MACHINE ERROR ------------------------- */

enum class MachineError : uint8_t {
    NONE,
    MCP23017_ERROR,
    MAX31865_ERROR,
    LCD_I2C_ERROR,
    SCALE_ERROR,
    SAFETY_ERROR
};

/* ----------------- STATE VARIABLES ------------------------- */

// Main machine state
inline MachineState machineState = MachineState::IDLE;

// Idle substate
inline IdleState idleState =
    IdleState::CHECKING_FOOD_COVER_OPENING_AND_CLOSING;

// Batch processing substate
inline BatchProcessingState batchProcessingState =
    BatchProcessingState::CLOSING_GATE;

// Food addition substate
inline AddingFoodState addingFoodState =
    AddingFoodState::GRINDING;

// Soil addition substate
inline AddingSoilState addingSoilState =
    AddingSoilState::DISPENSING_SOIL;

// Data acquisition substate
inline DataAcquisitionState dataAcquisitionState =
    DataAcquisitionState::MOVE_MIXER_TO_HOME;

// Machine error
inline MachineError machineError = MachineError::NONE;

#endif // STATE_MACHINE_H
