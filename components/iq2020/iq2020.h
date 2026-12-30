#pragma once
#include "esphome/core/component.h"
#include "esphome/components/socket/socket.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/api/custom_api_device.h"

#ifdef USE_BINARY_SENSOR
#include "esphome/components/binary_sensor/binary_sensor.h"
#endif
#ifdef USE_SENSOR
#include "esphome/components/sensor/sensor.h"
#endif
#ifdef USE_TEXT_SENSOR
#include "esphome/components/text_sensor/text_sensor.h"
#endif
#ifdef USE_IQ2020_BUTTON
#include "esphome/components/button/button.h"
#endif

#include <memory>
#include <string>
#include <vector>

#define IQ202BUFLEN 512
#define IQ2020OUTBUFLEN 64
#define FANCOUNT 4
#define FAN_JETS1 0
#define FAN_JETS2 1
#define FAN_JETS3 2
#define FAN_BLOWER 3                   // Fourth in the list of the IQ2020, after the three pumps
#define SWITCHCOUNT 13
#define SWITCH_RETRY_COUNT 3
#define SWITCH_RETRY_TIME 200
#define SWITCH_LIGHTS 0
#define SWITCH_SPALOCK 1
#define SWITCH_TEMPLOCK 2
#define SWITCH_CLEANCYCLE 3
#define SWITCH_SUMMERTIMER 4
#define SWITCH_JETS1 5
#define SWITCH_JETS2 6
#define SWITCH_JETS3 7
#define SWITCH_SALT_BOOST 8
#define SWITCH_AUDIO_POWER 9
#define SWITCH_ACTIVE 10               // Don't send anything on RS485 bus when disabled
#define SWITCH_ECON 11                 // Economy / sleep mode (moon and star on Hot Spot panels), part of the 0241 filter settings
#define SWITCH_BLOWER 12               // Blower, used by the fan with datapoint 3
#define SELECTCOUNT 6
#define SELECT_AUDIO_SOURCE 0
#define SELECT_LIGHTS1_COLOR 1         // Underwater lights color (0 to 7 for colors, 8 for cycle)
#define SELECT_LIGHTS2_COLOR 2         // Bartop lights color (0 to 7 for colors, 8 for cycle)
#define SELECT_LIGHTS3_COLOR 3         // Pillow lights color (0 to 7 for colors, 8 for cycle)
#define SELECT_LIGHTS4_COLOR 4         // Exterior lights color (0 to 7 for colors, 8 for cycle)
#define SELECT_LIGHTS_CYCLE_SPEED 5    // Lights cycle speed (0 to 3)
#define TEXTCOUNT 2
#define TEXT_SONG_TITLE 0              // Song title (Max 20 chars)
#define TEXT_ARTIST_NAME 1             // Artist name (Max 20 chars)
#define NUMBERCOUNT 13
#define NUMBER_AUDIO_VOLUME 0          // Audio volume (0 to 100, steps of 4)
#define NUMBER_AUDIO_TREBLE 1          // Audio treble (-5 to 5)
#define NUMBER_AUDIO_BASS 2            // Audio base (-5 to 5)
#define NUMBER_AUDIO_BALANCE 3         // Audio balance (-5 to 5)
#define NUMBER_AUDIO_SUBWOOFER 4       // Audio subwoofer (0 to 11) - "This one goes to 11".
#define NUMBER_SALT_POWER 5            // ACE/Freshwater Salt System Power Level (0 to 7)
#define NUMBER_SALT_STATUS 6           // ACE Status (0 to 15)
#define NUMBER_LIGHTS1_INTENSITY 7     // Underwater lights intensity (0 to 5)
#define NUMBER_LIGHTS2_INTENSITY 8     // Bartop lights intensity (0 to 5)
#define NUMBER_LIGHTS3_INTENSITY 9     // Pillow lights intensity (0 to 5)
#define NUMBER_LIGHTS4_INTENSITY 10    // Exterior lights intensity (0 to 5)
#define NUMBER_FILTER1_LENGTH 11       // Filter cycle 1 (F1) length in minutes (0 to 360, steps of 30)
#define NUMBER_FILTER2_LENGTH 12       // Filter cycle 2 (F2) length in minutes (0 to 360, steps of 30)
#define BUTTONCOUNT 4
#define BUTTON_SALT_TEST 0
#define BUTTON_RESET_CARTRIDGE 1
#define BUTTON_CONFIRM_MANUAL_TEST 2
#define BUTTON_REBOOT_CONTROLLER 3

// Coolzone heat pump modes (data byte 'aa' of command 0x1D07)
#define COOLZONE_MODE_HEAT_BOOST 0x00
#define COOLZONE_MODE_HEAT_SAVER 0x01
#define COOLZONE_MODE_CHILL      0x02
#define COOLZONE_MODE_AUTO_BOOST 0x03
#define COOLZONE_MODE_AUTO_SAVER 0x04
// Coolzone compressor states (data byte 'bb' of command 0x1D07)
#define COOLZONE_STATE_OFF       0x00
#define COOLZONE_STATE_STANDBY   0x01
#define COOLZONE_STATE_HEATING   0x02
#define COOLZONE_STATE_COOLING   0x04
// Climate action codes passed to the climate component
#define CLIMATE_ACT_OFF     0
#define CLIMATE_ACT_IDLE    1
#define CLIMATE_ACT_HEATING 2
#define CLIMATE_ACT_COOLING 3
#define NOT_SET -127
#define LIGHTS_COLOR_CYCLE_OFF 9 // Select value for a paused color cycle (optional 9th color option)

class IQ2020Component : public esphome::Component, public esphome::api::CustomAPIDevice {
public:
	// Direct mode (older boards): read with argument-less requests, see directPoll()
	int direct_ready = NOT_SET;      // 0105: ready light
	int direct_heat_raw = NOT_SET;   // 0101 last byte: 0x00 = heater off, 0x05 = on
	float direct_goal = NOT_SET;     // Requested set point, reached one confirmed step at a time
	float direct_from = NOT_SET;
	int direct_same = 0;
	int direct_round = 0;
	int direct_fail = 0;
	int direct_counter = 0;
	unsigned long direct_goal_time = 0;
	void directClimate();
	void directTemps(float target, float current);

	IQ2020Component() = default;
	explicit IQ2020Component(esphome::uart::UARTComponent *stream) : stream_{ stream } {}
	void set_uart_parent(esphome::uart::UARTComponent *parent) { this->stream_ = parent; }
	void set_buffer_size(size_t size) { this->buf_size_ = size; }
	void set_flow_control_pin(esphome::GPIOPin *flow_control_pin) { this->flow_control_pin_ = flow_control_pin; }
	void set_trigger_poll_pin(esphome::GPIOPin *trigger_poll_pin) { this->trigger_poll_pin_ = trigger_poll_pin; }
	void set_legacy_polling(bool legacy_polling) { this->legacy_polling_ = legacy_polling; }
	void set_ace_emulation(bool ace_emulation) { this->ace_emulation_ = ace_emulation; }
	void set_freshwater_emulation(bool freshwater_emulation) { this->freshwater_emulation_ = freshwater_emulation; }
	void set_audio_emulation(bool audio_emulation) { this->audio_emulation_ = audio_emulation; }
	void set_active(bool active) { this->active_ = active; setSwitchState(SWITCH_ACTIVE, active_); }
	void set_delay_start(int delay_start) { this->delay_start_ = delay_start; }
	void set_old_clock(bool old_clock) { this->old_clock_ = old_clock; }
	void set_coolzone_enabled(bool coolzone_enabled) { this->coolzone_enabled_ = coolzone_enabled; }
	bool isCoolzoneEnabled() { return this->coolzone_enabled_; }
	void set_polling_rate(int polling_rate) { this->polling_rate_ = polling_rate; }
	void set_module_lights(bool module_lights) { this->module_lights_ = module_lights; }
	void set_status_reads(bool status_reads) { this->status_reads_ = status_reads; }
#ifdef USE_BINARY_SENSOR
	void set_connected_sensor(esphome::binary_sensor::BinarySensor *connected) { this->connected_sensor_ = connected; }
	void set_connectionkit_sensor(esphome::binary_sensor::BinarySensor *present) { this->connectionkit_sensor_ = present; }
	void set_salt_boost_sensor(esphome::binary_sensor::BinarySensor *present) { this->salt_boost_sensor_ = present; }
	void set_salt_confirmed_sensor(esphome::binary_sensor::BinarySensor *present) { this->salt_confirmed_sensor_ = present; }
	void set_status_state1_sensor(esphome::binary_sensor::BinarySensor *present) { this->status_state1_ = present; }
	void set_status_state2_sensor(esphome::binary_sensor::BinarySensor *present) { this->status_state2_ = present; }
#endif
#ifdef USE_SENSOR
	void set_current_f_temp_sensor(esphome::sensor::Sensor *temp) { this->current_f_temp_sensor_ = temp; }
	void set_target_f_temp_sensor(esphome::sensor::Sensor *temp) { this->target_f_temp_sensor_ = temp; }
	void set_outlet_f_temp_sensor(esphome::sensor::Sensor *temp) { this->outlet_f_temp_sensor_ = temp; }
	void set_current_c_temp_sensor(esphome::sensor::Sensor *temp) { this->current_c_temp_sensor_ = temp; }
	void set_target_c_temp_sensor(esphome::sensor::Sensor *temp) { this->target_c_temp_sensor_ = temp; }
	void set_outlet_c_temp_sensor(esphome::sensor::Sensor *temp) { this->outlet_c_temp_sensor_ = temp; }
	void set_connection_count_sensor(esphome::sensor::Sensor *connection_count) { this->connection_count_sensor_ = connection_count; }
	void set_heater_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->heater_total_runtime_sensor_ = sensor; }
	void set_jets1_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->jets1_total_runtime_sensor_ = sensor; }
	void set_lifetime_runtime_sensor(esphome::sensor::Sensor *sensor) { this->lifetime_runtime_sensor_ = sensor; }
	void set_jets2_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->jets2_total_runtime_sensor_ = sensor; }
	void set_jets3_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->jets3_total_runtime_sensor_ = sensor; }
	void set_lights_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->lights_total_runtime_sensor_ = sensor; }
	void set_circ_pump_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->circ_pump_total_runtime_sensor_ = sensor; }
	void set_jet1_low_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->jet1_low_total_runtime_sensor_ = sensor; }
	void set_jet2_low_total_runtime_sensor(esphome::sensor::Sensor *sensor) { this->jet2_low_total_runtime_sensor_ = sensor; }
	void set_power_on_counter_sensor(esphome::sensor::Sensor *sensor) { this->power_on_counter_sensor_ = sensor; }
	void set_salt_content_sensor(esphome::sensor::Sensor *sensor) { this->salt_content_sensor_ = sensor; }
	void set_voltage_l1_sensor(esphome::sensor::Sensor *sensor) { this->voltage_l1_sensor_ = sensor; }
	void set_voltage_heater_sensor(esphome::sensor::Sensor *sensor) { this->voltage_heater_sensor_ = sensor; }
	void set_voltage_l2_sensor(esphome::sensor::Sensor *sensor) { this->voltage_l2_sensor_ = sensor; }
	void set_current_l1_sensor(esphome::sensor::Sensor *sensor) { this->current_l1_sensor_ = sensor; }
	void set_current_heater_sensor(esphome::sensor::Sensor *sensor) { this->current_heater_sensor_ = sensor; }
	void set_current_l2_sensor(esphome::sensor::Sensor *sensor) { this->current_l2_sensor_ = sensor; }
	void set_power_l1_sensor(esphome::sensor::Sensor *sensor) { this->power_l1_sensor_ = sensor; }
	void set_power_heater_sensor(esphome::sensor::Sensor *sensor) { this->power_heater_sensor_ = sensor; }
	void set_power_l2_sensor(esphome::sensor::Sensor *sensor) { this->power_l2_sensor_ = sensor; }
	void set_pcb_f_temperature_sensor(esphome::sensor::Sensor *sensor) { this->pcb_f_temperature_sensor_ = sensor; }
	void set_pcb_c_temperature_sensor(esphome::sensor::Sensor *sensor) { this->pcb_c_temperature_sensor_ = sensor; }
	void set_buttons_sensor(esphome::sensor::Sensor *sensor) { this->buttons_sensor_ = sensor; }
	void set_logo_lights_sensor(esphome::sensor::Sensor *sensor) { this->logo_lights_sensor_ = sensor; }
	void set_logo_lights_raw_sensor(esphome::sensor::Sensor *sensor) { this->logo_lights_raw_sensor_ = sensor; }
	void set_lights_intensity_sensor(esphome::sensor::Sensor *sensor) { this->lights_intensity_sensor_ = sensor; }
	void set_lights_intensity_underwater_sensor(esphome::sensor::Sensor *sensor) { this->lights_intensity_underwater_sensor_ = sensor; }
	void set_lights_intensity_bartop_sensor(esphome::sensor::Sensor *sensor) { this->lights_intensity_bartop_sensor_ = sensor; }
	void set_lights_intensity_pillow_sensor(esphome::sensor::Sensor *sensor) { this->lights_intensity_pillow_sensor_ = sensor; }
	void set_lights_intensity_exterior_sensor(esphome::sensor::Sensor *sensor) { this->lights_intensity_exterior_sensor_ = sensor; }
	void set_lights_color_underwater_sensor(esphome::sensor::Sensor *sensor) { this->lights_color_underwater_sensor_ = sensor; }
	void set_lights_color_bartop_sensor(esphome::sensor::Sensor *sensor) { this->lights_color_bartop_sensor_ = sensor; }
	void set_lights_color_pillow_sensor(esphome::sensor::Sensor *sensor) { this->lights_color_pillow_sensor_ = sensor; }
	void set_lights_color_exterior_sensor(esphome::sensor::Sensor *sensor) { this->lights_color_exterior_sensor_ = sensor; }
	void set_lights_main_loop_speed_sensor(esphome::sensor::Sensor *sensor) { this->lights_main_loop_speed_sensor_ = sensor; }
	void set_iq_va_sensor(esphome::sensor::Sensor *sensor) { this->iq_va_sensor_ = sensor; }
	void set_iq_vb_sensor(esphome::sensor::Sensor *sensor) { this->iq_vb_sensor_ = sensor; }
	void set_iq_vc_sensor(esphome::sensor::Sensor *sensor) { this->iq_vc_sensor_ = sensor; }
	void set_iq_orp_sensor(esphome::sensor::Sensor *sensor) { this->iq_orp_sensor_ = sensor; }
	void set_iq_chlorine_sensor(esphome::sensor::Sensor *sensor) { this->iq_chlorine_sensor_ = sensor; }
	void set_iq_ph_sensor(esphome::sensor::Sensor *sensor) { this->iq_ph_sensor_ = sensor; }
	void set_iq_hoursleft_sensor(esphome::sensor::Sensor *sensor) { this->iq_hoursleft_sensor_ = sensor; }
	void set_rtc_timestamp_sensor(esphome::sensor::Sensor *sensor) { this->rtc_timestamp_sensor_ = sensor; }
	void set_coolzone_mode_raw_sensor(esphome::sensor::Sensor *sensor) { this->coolzone_mode_raw_sensor_ = sensor; }
	void set_coolzone_state_raw_sensor(esphome::sensor::Sensor *sensor) { this->coolzone_state_raw_sensor_ = sensor; }
	void set_salt_cartridge_age_days_sensor(esphome::sensor::Sensor *sensor) { this->salt_cartridge_age_days_sensor_ = sensor; }
	void set_salt_days_since_manual_test_sensor(esphome::sensor::Sensor *sensor) { this->salt_days_since_manual_test_sensor_ = sensor; }
	void set_salt_generation_hours_sensor(esphome::sensor::Sensor *sensor) { this->salt_generation_hours_sensor_ = sensor; }
	void set_salt_error_code_sensor(esphome::sensor::Sensor *sensor) { this->salt_error_code_sensor_ = sensor; }
#endif
#ifdef USE_TEXT_SENSOR
	void set_version_sensor(esphome::text_sensor::TextSensor *text) { this->version_sensor_ = text; }
	void set_rtc_datetime_sensor(esphome::text_sensor::TextSensor *text) { this->rtc_datetime_sensor_ = text; }
	void set_salt_module_status_sensor(esphome::text_sensor::TextSensor *text) { this->salt_module_status_sensor_ = text; }
	void set_salt_level_friendly_sensor(esphome::text_sensor::TextSensor *text) { this->salt_level_friendly_sensor_ = text; }
#endif
#ifdef USE_IQ2020_BUTTON
	void buttonAction(unsigned int buttonid);
#endif

	void setup() override;
	void loop() override;
	void dump_config() override;
	void on_shutdown() override;

	float get_setup_priority() const override { return esphome::setup_priority::AFTER_WIFI; }

	void set_port(uint16_t port) { this->port_ = port; }
	void switchAction(unsigned int switchid, int state);
#ifdef USE_IQ2020_SELECT
	void selectAction(unsigned int selectid, int state);
#endif
#ifdef USE_IQ2020_NUMBER
	void numberAction(unsigned int numberid, int state);
#endif
	void setTempAction(float newtemp);
	void setCoolzoneMode(int mode);
	void setTime(int hour, int minute, int second, int year, int month, int day);

protected:
	void publish_sensor();
	void setAudioButton(int button);

	void accept();
	void cleanup();
	void read();
	void flush();
	void write();

	size_t buf_index(size_t pos) { return pos & (this->buf_size_ - 1); }
	/// Return the number of consecutive elements that are ahead of @p pos in memory.
	size_t buf_ahead(size_t pos) { return (pos | (this->buf_size_ - 1)) - pos + 1; }

	struct Client {
		Client(std::unique_ptr<esphome::socket::Socket> socket, std::string identifier, size_t position);

		std::unique_ptr<esphome::socket::Socket> socket{ nullptr };
		std::string identifier{};
		bool disconnected{ false };
		size_t position{ 0 };
	};

	esphome::uart::UARTComponent *stream_{ nullptr };
	uint16_t port_;
	size_t buf_size_;
	esphome::GPIOPin *flow_control_pin_{ nullptr };
	esphome::GPIOPin *trigger_poll_pin_{ nullptr };
	bool legacy_polling_;
	bool ace_emulation_;
	unsigned char ace_flags = 1;     // 0x01 = Functioning, 0x04 = Boosting, 0x08 = Testing
	unsigned char ace_status = 3;    // 0 to 7 with 3 or 4 being ideal.
	bool freshwater_emulation_;
	bool audio_emulation_;
	bool active_;
	int delay_start_ = 30;              // Seconds to keep active off at boot before switching it on
	unsigned long activate_at_ = 0;     // millis timestamp to switch active on (0 = nothing scheduled)
	bool old_clock_;
	bool coolzone_enabled_ = false;
	unsigned char audio_module_address = 0x33; // There are two audio modules at 0x33 or 0x1D.
	int polling_rate_;

#ifdef USE_BINARY_SENSOR
	esphome::binary_sensor::BinarySensor *connected_sensor_;
	esphome::binary_sensor::BinarySensor *connectionkit_sensor_;
	esphome::binary_sensor::BinarySensor *salt_boost_sensor_;
	esphome::binary_sensor::BinarySensor *salt_confirmed_sensor_;
	esphome::binary_sensor::BinarySensor *status_state1_;
	esphome::binary_sensor::BinarySensor *status_state2_;
#endif
#ifdef USE_SENSOR
	esphome::sensor::Sensor *current_f_temp_sensor_;
	esphome::sensor::Sensor *target_f_temp_sensor_;
	esphome::sensor::Sensor *outlet_f_temp_sensor_;
	esphome::sensor::Sensor *current_c_temp_sensor_;
	esphome::sensor::Sensor *target_c_temp_sensor_;
	esphome::sensor::Sensor *outlet_c_temp_sensor_;
	esphome::sensor::Sensor *connection_count_sensor_;
	esphome::sensor::Sensor *heater_total_runtime_sensor_;
	esphome::sensor::Sensor *jets1_total_runtime_sensor_;
	esphome::sensor::Sensor *lifetime_runtime_sensor_;
	esphome::sensor::Sensor *jets2_total_runtime_sensor_;
	esphome::sensor::Sensor *jets3_total_runtime_sensor_;
	esphome::sensor::Sensor *lights_total_runtime_sensor_;
	esphome::sensor::Sensor *circ_pump_total_runtime_sensor_;
	esphome::sensor::Sensor *jet1_low_total_runtime_sensor_;
	esphome::sensor::Sensor *jet2_low_total_runtime_sensor_;
	esphome::sensor::Sensor *power_on_counter_sensor_;
	esphome::sensor::Sensor *salt_content_sensor_;
	esphome::sensor::Sensor *voltage_l1_sensor_;
	esphome::sensor::Sensor *voltage_heater_sensor_;
	esphome::sensor::Sensor *voltage_l2_sensor_;
	esphome::sensor::Sensor *current_l1_sensor_;
	esphome::sensor::Sensor *current_heater_sensor_;
	esphome::sensor::Sensor *current_l2_sensor_;
	esphome::sensor::Sensor *power_l1_sensor_;
	esphome::sensor::Sensor *power_heater_sensor_;
	esphome::sensor::Sensor *power_l2_sensor_;
	esphome::sensor::Sensor *pcb_f_temperature_sensor_;
	esphome::sensor::Sensor *pcb_c_temperature_sensor_;
	esphome::sensor::Sensor *buttons_sensor_;
	esphome::sensor::Sensor *logo_lights_sensor_;
	esphome::sensor::Sensor *logo_lights_raw_sensor_;
	esphome::sensor::Sensor *lights_intensity_sensor_;
	esphome::sensor::Sensor *lights_intensity_underwater_sensor_;
	esphome::sensor::Sensor *lights_intensity_bartop_sensor_;
	esphome::sensor::Sensor *lights_intensity_pillow_sensor_;
	esphome::sensor::Sensor *lights_intensity_exterior_sensor_;
	esphome::sensor::Sensor *lights_color_underwater_sensor_;
	esphome::sensor::Sensor *lights_color_bartop_sensor_;
	esphome::sensor::Sensor *lights_color_pillow_sensor_;
	esphome::sensor::Sensor *lights_color_exterior_sensor_;
	esphome::sensor::Sensor *lights_main_loop_speed_sensor_;
	esphome::sensor::Sensor *iq_va_sensor_;
	esphome::sensor::Sensor *iq_vb_sensor_;
	esphome::sensor::Sensor *iq_vc_sensor_;
	esphome::sensor::Sensor *iq_orp_sensor_;
	esphome::sensor::Sensor *iq_chlorine_sensor_;
	esphome::sensor::Sensor *iq_ph_sensor_;
	esphome::sensor::Sensor *iq_hoursleft_sensor_;
	esphome::sensor::Sensor *rtc_timestamp_sensor_;
	esphome::sensor::Sensor *coolzone_mode_raw_sensor_;
	esphome::sensor::Sensor *coolzone_state_raw_sensor_;
	esphome::sensor::Sensor *salt_cartridge_age_days_sensor_;
	esphome::sensor::Sensor *salt_days_since_manual_test_sensor_;
	esphome::sensor::Sensor *salt_generation_hours_sensor_;
	esphome::sensor::Sensor *salt_error_code_sensor_;
#endif
#ifdef USE_TEXT_SENSOR
	esphome::text_sensor::TextSensor *version_sensor_;
	esphome::text_sensor::TextSensor *rtc_datetime_sensor_;
	esphome::text_sensor::TextSensor *salt_module_status_sensor_;
	esphome::text_sensor::TextSensor *salt_level_friendly_sensor_;
#endif

	std::unique_ptr<uint8_t[]> buf_{};
	size_t buf_head_{ 0 };
	size_t buf_tail_{ 0 };

	std::unique_ptr<esphome::socket::Socket> socket_{};
	std::vector<Client> clients_{};
	std::string versionstr;
	int switch_state[SWITCHCOUNT];   // Current state of all switches
	int switch_pending[SWITCHCOUNT]; // Desired state of all switches
#ifdef USE_IQ2020_SELECT
	int select_state[SELECTCOUNT];   // Current state of all selects
	int select_pending[SELECTCOUNT]; // Desired state of all selects
	int lights_cycle_on[4] = { 0, 0, 0, 0 };      // Per light zone: color cycle running (lights status byte 12+zone)
	int lights_cycle_speed[4] = { 0, 0, 0, 0 };   // Per light zone: color cycle speed 0-3 (lights status byte 16+zone)
	int lights_color_raw[4] = { 1, 1, 1, 1 };     // Per light zone: raw color byte, 1-7 colors, 8 = cycle, 0 = cycle off (lights status byte 20+zone)
	int lights_cycle_request[4] = { 0, 0, 0, 0 }; // Per light zone: 1 = start/keep the cycle, -1 = stop it, 0 = no request
	int lights_cycle_frozen[4] = { 0, 0, 0, 0 };  // Per light zone: cycle was stopped mid-way, so the shown color is not the color byte
#endif
#ifdef USE_IQ2020_NUMBER
	int number_state[NUMBERCOUNT];   // Current state of all numbers
	int number_pending[NUMBERCOUNT]; // Desired state of all numbers
#endif
	unsigned long connectionKit = 0; // The time the spa connection kit was last seen
	int version_poll_count = 0;     // Number of version poll attempts made
	bool version_polling_done = false; // Stop gating polling on the version string (got it, gave up, or not configured)
	int got_audio_data = 0;
	int got_iq_data = 0;
	unsigned long last_iq_poll = 0;
	bool temp_celsius = false;
	int temp_action = NOT_SET;
	int coolzone_mode = NOT_SET;    // Last known coolzone mode (0x00 to 0x04)
	int coolzone_state = NOT_SET;  // Last known coolzone compressor state (0x00, 0x01, 0x02, 0x04)
	int coolzone_present = NOT_SET; // -127 unknown, 0 not installed (FFFF), 1 installed
	float target_temp = NOT_SET;
	float current_temp = NOT_SET;
	float outlet_temp = NOT_SET;
	float pending_temp = NOT_SET;
	float pending_temp_cmd = NOT_SET;
	int pending_temp_retry = 0;
	unsigned long next_poll = 0;
	unsigned long next_retry = 0;
	unsigned long last_pin_check_time = 0;
	int next_retry_count = 0;
	int salt_power = NOT_SET; // This is polled too frequently to send to HA each time.
	int salt_content = NOT_SET; // This is polled too frequently to send to HA each time.
	unsigned char salt_module_address = 0x29; // Last seen salt module address (0x24 legacy ACE, 0x29 freshwater salt).
	std::string audio_song_title;
	std::string audio_artist_name;

	// IQ2020 processing
	int nextPossiblePacket();
	unsigned char processingBuffer[IQ202BUFLEN];
	unsigned char outboundBuffer[IQ2020OUTBUFLEN];
	int processingBufferLen = 0;
	void processRawIQ2020Data(unsigned char *data, int len);
	int processIQ2020Command();
	void sendIQ2020Command(unsigned char dst, unsigned char src, unsigned char op, unsigned char *data, int len);
	void setSwitchState(unsigned int switchid, int state);
	void setSelectState(unsigned int selectid, int state);
	void setNumberState(unsigned int numberid, int value);
	void pollState();
	int climateActionCode();

	// Direct mode for older boards: the lights module (0x20) is driven directly and the
	// switch states are read with argument-less 0x0B requests instead of the 0x0256 status poll.
	struct DirectTxItem { unsigned char dst; unsigned char src; unsigned char len; unsigned char data[6]; };
	bool module_lights_ = false;
	bool status_reads_ = false;
	DirectTxItem dtxq[24];
	int dtxq_head = 0;
	int dtxq_count = 0;
	unsigned long dtxq_next = 0;
	unsigned long last_rx_time = 0;
	int dl_int[4] = { -1, -1, -1, -1 };
	int dl_col[4] = { -1, -1, -1, -1 };
	int dl_int_target[4] = { -1, -1, -1, -1 };
	int dl_col_target[4] = { -1, -1, -1, -1 };
	int dl_int_steps[4] = { 0, 0, 0, 0 };
	int dl_col_steps[4] = { 0, 0, 0, 0 };
	int dl_spd[4] = { -1, -1, -1, -1 };
	int dl_spd_target = -1;
	int dl_spd_steps = 0;
	void directQueue(unsigned char dst, unsigned char src, unsigned char b0, unsigned char b1, int b2 = -1, int b3 = -1);
	void directProcessQueue();
	void directPoll();
	void directLightsReply(int reg, unsigned char* vals);
	void directStepIntensity(int zone);
	void directStepColor(int zone);
	void directStepSpeed();
#ifdef USE_SENSOR
	esphome::sensor::Sensor *directCounterSensor(unsigned char reg);
#endif
};

extern IQ2020Component* g_iq2020_main;
