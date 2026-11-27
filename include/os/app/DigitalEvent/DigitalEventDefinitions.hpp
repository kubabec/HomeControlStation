#ifndef DIGITAL_EVENT_DEFINITIONS_HPP
#define DIGITAL_EVENT_DEFINITIONS_HPP

#define DIGITAL_EVENT_FIRED_MSG_ID 100
#define DIGITAL_EVENT_CONFIRMED_MSG_ID 101
#define DIGITAL_EVENT_FIRED_WITH_SOURCE_MSG_ID 102
#define DIGITAL_EVENT_CAPABILITY_REQUEST_MSG_ID 103
#define DIGITAL_EVENT_CAPABILITY_RESPONSE_MSG_ID 104
#define DIGITAL_EVENT_V2_FIRED_MSG_ID 105
#define DIGITAL_EVENT_V2_CONFIRMED_MSG_ID 106
#define DIGITAL_EVENT_SOURCE_MAX_LENGTH 31

#include <Arduino.h>

/**
 * @file include/os/app/DigitalEvent/DigitalEventDefinitions.hpp
 * @brief Digital event definitions and handlers for the Home Control Station.
 */

/** @brief One source-aware event occurrence used by runtime queues and diagnostics. */
struct DigitalEventOccurrence
{
	uint64_t eventId = 0;
	String source = "Legacy";
	/** Occurrence time (TimeMaster RTC) formatted as YYYY.MM.DD HH:MM:SS; empty when never occurred. */
	String time = "";
};

#endif
