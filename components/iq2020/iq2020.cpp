#include "iq2020.h"
#include "fan/iq2020_fan.h"
#include "switch/iq2020_switch.h"
#ifdef USE_IQ2020_BUTTON
#include "button/iq2020_button.h"
#endif
#ifdef USE_IQ2020_SELECT
#include "select/iq2020_select.h"
#endif
#ifdef USE_IQ2020_TEXT
#include "text/iq2020_text.h"
#endif
#ifdef USE_IQ2020_NUMBER
#include "number/iq2020_number.h"
#endif
#include "climate/iq2020_climate.h"

#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#include "esphome/core/util.h"
#include "esphome/core/version.h"

#include "esphome/components/network/util.h"
#include "esphome/components/socket/socket.h"

static const char* TAG = "iq2020";

// These globals are ugly, but I can't figure out the correct system yet.
IQ2020Component* g_iq2020_main = NULL;
esphome::iq2020_switch::IQ2020Switch* g_iq2020_switch[SWITCHCOUNT];
#ifdef USE_IQ2020_SELECT
esphome::iq2020_select::IQ2020Select* g_iq2020_select[SELECTCOUNT];
#endif
#ifdef USE_IQ2020_TEXT
esphome::iq2020_text::IQ2020Text* g_iq2020_text[TEXTCOUNT];
#endif
esphome::iq2020_fan::IQ2020Fan* g_iq2020_fan[FANCOUNT];
#ifdef USE_IQ2020_NUMBER
esphome::iq2020_number::IQ2020Number* g_iq2020_number[NUMBERCOUNT];
#endif
#ifdef USE_IQ2020_BUTTON
esphome::iq2020_button::IQ2020Button* g_iq2020_button[BUTTONCOUNT];
#endif
esphome::iq2020_climate::IQ2020Climate* g_iq2020_climate = NULL;

using namespace esphome;

float fahrenheit_to_celsius(float f) { return (f - 32) * 5 / 9; }
float celsius_to_fahrenheit(float c) { return c * 9 / 5 + 32; }
int readCounter(unsigned char* data, int offset) { return (data[offset]) + (data[offset + 1] << 8) + (data[offset + 2] << 16) + (data[offset + 3] << 24); }
int readCounterEx(unsigned char* data, int offset) { return (data[offset] << 24) + (data[offset + 1] << 16) + (data[offset + 2] << 8) + (data[offset + 3]); }
static const char *salt_level_friendly_text(int salt_level) {
	if (salt_level <= 24) return "red-low";
	if (salt_level <= 36) return "yellow-low";
	if (salt_level <= 84) return "green";
	if (salt_level <= 96) return "yellow-high";
	return "red-high";
}

void IQ2020Component::setup() {
	for (int i = 0; i < SWITCHCOUNT; i++) { switch_state[i] = switch_pending[i] = NOT_SET; }
#ifdef USE_IQ2020_SELECT
	for (int i = 0; i < SELECTCOUNT; i++) { select_state[i] = select_pending[i] = NOT_SET; }
#endif
#ifdef USE_IQ2020_NUMBER
	for (int i = 0; i < NUMBERCOUNT; i++) { number_state[i] = number_pending[i] = NOT_SET; }
#endif

	g_iq2020_main = this;
	if (this->flow_control_pin_ != nullptr) { this->flow_control_pin_->setup(); }
	if (this->trigger_poll_pin_ != nullptr) {
		this->trigger_poll_pin_->pin_mode(gpio::FLAG_INPUT);
		this->trigger_poll_pin_->setup();
	}
	//ESP_LOGD(TAG, "Setting up IQ2020...");

	// The make_unique() wrapper doesn't like arrays, so initialize the unique_ptr directly.
	this->buf_ = std::unique_ptr<uint8_t[]>{ new uint8_t[this->buf_size_] };

	if (this->port_ != 0) {
		struct sockaddr_storage bind_addr;
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2023, 4, 0)
		socklen_t bind_addrlen = socket::set_sockaddr_any(reinterpret_cast<struct sockaddr*>(&bind_addr), sizeof(bind_addr), this->port_);
#else
		socklen_t bind_addrlen = socket::set_sockaddr_any(reinterpret_cast<struct sockaddr*>(&bind_addr), sizeof(bind_addr), htons(this->port_));
#endif
		this->socket_ = socket::socket_ip(SOCK_STREAM, PF_INET);
		this->socket_->setblocking(false);
		this->socket_->bind(reinterpret_cast<struct sockaddr*>(&bind_addr), bind_addrlen);
		this->socket_->listen(8);
	}

	this->publish_sensor();

#ifdef USE_IQ2020_NUMBER
	setNumberState(NUMBER_SALT_STATUS, ace_status);
#endif

	// Enable coolzone modes on the climate control if configured. This runs after the climate
	// component's own setup(), so g_iq2020_climate is available here.
	if (coolzone_enabled_ && (g_iq2020_climate != NULL)) { g_iq2020_climate->enableCoolzone(); }

	// If configured active, hold off by starting inactive and switching active on after delay_start_ seconds.
	if (active_ && (delay_start_ > 0)) {
		active_ = false;
		setSwitchState(SWITCH_ACTIVE, false);
		activate_at_ = ::millis() + (delay_start_ * 1000);
	}

	// Send initial polling commands
	next_poll = ::millis() + 5000;
	pollState();
}

void IQ2020Component::loop() {
	this->accept();
	this->read();
	this->flush();
	this->write();
	this->cleanup();
	this->directProcessQueue();

	unsigned long now = ::millis();
	// Startup delay expired: switch active on, same as an automation toggling it to true.
	if ((activate_at_ != 0) && (now >= activate_at_)) {
		activate_at_ = 0;
		set_active(true);
	}
	// Check if there is any pending commands that need retry
	if ((next_retry_count > 0) && (next_retry < now)) {
		for (int switchid = 0; switchid < SWITCHCOUNT; switchid++) {
			if (switch_pending[switchid] != NOT_SET) {
				ESP_LOGE(TAG, "Retry switch %d set to %d", switchid, switch_pending[switchid]);
				switchAction(switchid, switch_pending[switchid]); // Try again
				next_retry_count--; // Setup for the next retry
				next_retry = ::millis() + SWITCH_RETRY_TIME;
				break; // Only retry one command
			}
		}
#ifdef USE_IQ2020_SELECT
		for (int selectid = 0; selectid < SELECTCOUNT; selectid++) {
			if (select_pending[selectid] != NOT_SET) {
				ESP_LOGE(TAG, "Retry select %d set to %d", selectid, select_pending[selectid]);
				selectAction(selectid, select_pending[selectid]); // Try again
				next_retry_count--; // Setup for the next retry
				next_retry = ::millis() + SWITCH_RETRY_TIME;
				break; // Only retry one command
			}
		}
#endif
#ifdef USE_IQ2020_NUMBER
		for (int numberid = 0; numberid < NUMBERCOUNT; numberid++) {
			if (number_pending[numberid] != NOT_SET) {
				ESP_LOGE(TAG, "Retry number %d set to %d", numberid, number_pending[numberid]);
				numberAction(numberid, number_pending[numberid]); // Try again
				next_retry_count--; // Setup for the next retry
				next_retry = ::millis() + SWITCH_RETRY_TIME;
				break; // Only retry one command
			}
		}
#endif
		// No commands that need retry, clear the retry state
		next_retry_count = 0;
	}

	// Check if it's time to poll for state. We poll each 10 seconds, but add 50 seconds if we get status.
	if ((connectionKit != 1) && ((connectionKit + 65000) < now)) { // If the connection kit is install, we don't poll
		ESP_LOGD(TAG, "Spa Connection Kit Removed");
#ifdef USE_BINARY_SENSOR
		if (this->connectionkit_sensor_) { this->connectionkit_sensor_->publish_state(false); }
#endif
		connectionKit = 1;
	}
	if (this->trigger_poll_pin_ != nullptr) {
		// Check if pin goes high, if it does then lets log something... for now...
		bool pinState = this->trigger_poll_pin_->digital_read();
		// Grace period if the event hasnt fired in the last second
		if (pinState && (now - last_pin_check_time >= 1000)) {
			ESP_LOGD(TAG, "Trigger Pin High, issuing poll.");
			last_pin_check_time = now; // Update the last check time
			pollState();
		}
	}

	bool iq_retry_due = active_ && (got_iq_data == 3) && ((now - last_iq_poll) >= (this->polling_rate_ * 1000UL));
	if ((next_poll < now) || iq_retry_due) { next_poll = now + 5000; pollState(); }
}

void IQ2020Component::dump_config() {
	ESP_LOGCONFIG(TAG, "IQ2020:");
#if ESPHOME_VERSION_CODE >= VERSION_CODE(2026, 7, 0)
	char use_address_buf[esphome::network::USE_ADDRESS_BUFFER_SIZE];
	ESP_LOGCONFIG(TAG, "  Address: %s:%u", esphome::network::get_use_address_to(use_address_buf), this->port_);
#else
	ESP_LOGCONFIG(TAG, "  Address: %s:%u", esphome::network::get_use_address(), this->port_);
#endif
	LOG_PIN("  Flow Control Pin: ", this->flow_control_pin_);
	LOG_PIN("  Trigger Poll Pin: ", this->trigger_poll_pin_);
	if (this->ace_emulation_) { ESP_LOGCONFIG(TAG, "  Ace Emulation Enabled"); }
	if (this->freshwater_emulation_) { ESP_LOGCONFIG(TAG, "  Freshwater Emulation Enabled"); }
	if (this->audio_emulation_) { ESP_LOGCONFIG(TAG, "  Audio Emulation Enabled"); }
	if (this->old_clock_) { ESP_LOGCONFIG(TAG, "  Old Clock Mode Enabled (month 0-11)"); }
	ESP_LOGCONFIG(TAG, "  Polling Rate: %d", this->polling_rate_);
#ifdef USE_BINARY_SENSOR
	LOG_BINARY_SENSOR("  ", "Connected:", this->connected_sensor_);
#endif
#ifdef USE_SENSOR
	LOG_SENSOR("  ", "Connection count:", this->connection_count_sensor_);
#endif
}

void IQ2020Component::on_shutdown() {
	for (const Client& client : this->clients_)
		client.socket->shutdown(SHUT_RDWR);
}

void IQ2020Component::publish_sensor() {
#ifdef USE_BINARY_SENSOR
	if (this->connected_sensor_)
		this->connected_sensor_->publish_state(this->clients_.size() > 0);
#endif
#ifdef USE_SENSOR
	if (this->connection_count_sensor_)
		this->connection_count_sensor_->publish_state(this->clients_.size());
#endif
}

void IQ2020Component::accept() {
    if (!this->socket_) return;
	struct sockaddr_storage client_addr;
	socklen_t client_addrlen = sizeof(client_addr);
	std::unique_ptr<socket::Socket> socket = this->socket_->accept(reinterpret_cast<struct sockaddr*>(&client_addr), &client_addrlen);
	if (!socket) return;

	socket->setblocking(false);
	std::string identifier = inet_ntoa(reinterpret_cast<struct sockaddr_in*>(&client_addr)->sin_addr);
	this->clients_.emplace_back(std::move(socket), identifier, this->buf_head_);
	ESP_LOGD(TAG, "New client connected from %s", identifier.c_str());
	this->publish_sensor();
}

void IQ2020Component::cleanup() {
	auto discriminator = [](const Client& client) { return !client.disconnected; };
	auto last_client = std::partition(this->clients_.begin(), this->clients_.end(), discriminator);
	if (last_client != this->clients_.end()) {
		this->clients_.erase(last_client, this->clients_.end());
		this->publish_sensor();
	}
}

void IQ2020Component::read() {
	size_t len = 0;
	int available;
	while ((available = this->stream_->available()) > 0) {
		size_t free = this->buf_size_ - (this->buf_head_ - this->buf_tail_);
		if (free == 0) {
			// Only overwrite if nothing has been added yet, otherwise give flush() a chance to empty the buffer first.
			if (len > 0)
				return;

			ESP_LOGE(TAG, "Incoming bytes available, but outgoing buffer is full: stream will be corrupted!");
			free = std::min<size_t>(available, this->buf_size_);
			this->buf_tail_ += free;
			for (Client& client : this->clients_) {
				if (client.position < this->buf_tail_) {
					ESP_LOGD(TAG, "Dropped %u pending bytes for client %s", this->buf_tail_ - client.position, client.identifier.c_str());
					client.position = this->buf_tail_;
				}
			}
		}

		// Fill all available contiguous space in the ring buffer.
		len = std::min<size_t>(available, std::min<size_t>(this->buf_ahead(this->buf_head_), free));
		this->stream_->read_array(&this->buf_[this->buf_index(this->buf_head_)], len);
		processRawIQ2020Data(&this->buf_[this->buf_index(this->buf_head_)], len); // Process incoming IQ2020 data
		this->buf_head_ += len;
	}
}

void IQ2020Component::flush() {
	ssize_t written;
	this->buf_tail_ = this->buf_head_;
	for (Client& client : this->clients_) {
		if (client.disconnected || client.position == this->buf_head_)
			continue;

		// Split the write into two parts: from the current position to the end of the ring buffer, and from the start
		// of the ring buffer until the head. The second part might be zero if no wraparound is necessary.
		struct iovec iov[2];
		iov[0].iov_base = &this->buf_[this->buf_index(client.position)];
		iov[0].iov_len = std::min(this->buf_head_ - client.position, this->buf_ahead(client.position));
		iov[1].iov_base = &this->buf_[0];
		iov[1].iov_len = this->buf_head_ - (client.position + iov[0].iov_len);
		if ((written = client.socket->writev(iov, 2)) > 0) {
			client.position += written;
		}
		else if (written == 0 || errno == ECONNRESET) {
			ESP_LOGD(TAG, "Client %s disconnected", client.identifier.c_str());
			client.disconnected = true;
			continue;  // don't consider this client when calculating the tail position
		}
		else if (errno == EWOULDBLOCK || errno == EAGAIN) {
			// Expected if the (TCP) transmit buffer is full, nothing to do.
		}
		else {
			ESP_LOGE(TAG, "Failed to write to client %s with error %d!", client.identifier.c_str(), errno);
		}

		this->buf_tail_ = std::min(this->buf_tail_, client.position);
	}
}

void IQ2020Component::write() {
	uint8_t buf[128];
	ssize_t read;
	for (Client& client : this->clients_) {
		if (client.disconnected)
			continue;

		while ((read = client.socket->read(&buf, sizeof(buf))) > 0) {
			if (this->flow_control_pin_ != nullptr) { this->flow_control_pin_->digital_write(true); }
			this->stream_->write_array(buf, read);
			this->stream_->flush();
			if (this->flow_control_pin_ != nullptr) { this->flow_control_pin_->digital_write(false); }
		}

		if (read == 0 || errno == ECONNRESET) {
			ESP_LOGD(TAG, "Client %s disconnected", client.identifier.c_str());
			client.disconnected = true;
		}
		else if (errno == EWOULDBLOCK || errno == EAGAIN) {
			// Expected if the (TCP) receive buffer is empty, nothing to do.
		}
		else {
			ESP_LOGD(TAG, "Failed to read from client %s with error %d!", client.identifier.c_str(), errno);
		}
	}
}

void IQ2020Component::processRawIQ2020Data(unsigned char* data, int len) {
	last_rx_time = ::millis();
	if ((len > IQ202BUFLEN) || ((processingBufferLen + len) > IQ202BUFLEN)) { ESP_LOGD(TAG, "Receive buffer is overflowing!"); processingBufferLen = 0; return; }
	if (processingBufferLen == 0) { memset(processingBuffer, 0, IQ202BUFLEN); }
	memcpy(processingBuffer + processingBufferLen, data, len);
	processingBufferLen += len;
	int processedData = 0;
	while ((processedData = processIQ2020Command()) > 0) {
		// Move the remaining data to the front of the buffer
		if (processedData < processingBufferLen) { memmove(processingBuffer, processingBuffer + processedData, processingBufferLen - processedData); }
		processingBufferLen -= processedData;
	}
}

int IQ2020Component::nextPossiblePacket() {
	for (int i = 1; i < processingBufferLen; i++) { if (processingBuffer[i] == 0x1C) return i; }
	return processingBufferLen;
}

void IQ2020Component::setAudioButton(int button) {
#ifdef USE_SENSOR
	if (this->buttons_sensor_) this->buttons_sensor_->publish_state(button);
	if (this->buttons_sensor_) {
		this->set_timeout(150, [this]() {
			this->buttons_sensor_->publish_state(0);
			});
	}
#endif
}

int IQ2020Component::processIQ2020Command() {
	if (processingBufferLen < 6) return 0; // Need more data
	// operation flag 0x00 seen being sent to audio module when turning device off
	if ((processingBuffer[0] != 0x1C) || ((processingBuffer[4] != 0x40) && (processingBuffer[4] != 0x80) && (processingBuffer[4] != 0x00))) { ESP_LOGD(TAG, "Receive buffer out of sync!"); return nextPossiblePacket(); } // Out of sync
	int cmdlen = 6 + processingBuffer[3];
	if (processingBufferLen < cmdlen) return 0; // Need more data
	unsigned char checksum = 0; // Compute the checksum
	for (int i = 1; i < (cmdlen - 1); i++) { checksum += processingBuffer[i]; }
	if (processingBuffer[cmdlen - 1] != (checksum ^ 0xFF)) { ESP_LOGD(TAG, "Invalid checksum. Got 0x%02x, expected 0x%02x.", processingBuffer[cmdlen - 1], (checksum ^ 0xFF)); return nextPossiblePacket(); }
	//ESP_LOGD(TAG, "IQ2020 data, dst:%02x src:%02x op:%02x datalen:%d", processingBuffer[1], processingBuffer[2], processingBuffer[4], processingBuffer[3]);

	// Spa Connection Kit -> IQ2020 Request
	if ((processingBuffer[1] == 0x01) && (processingBuffer[2] == 0x1F) && (processingBuffer[4] == 0x40)) {
		// This is a request command from the SPA connection kit, take note of this.
		// Presence of this device will cause us to no longer poll for state since this device will do it for us.
		if (connectionKit <= 1) {
			ESP_LOGD(TAG, "Spa Connection Kit Detected");
#ifdef USE_BINARY_SENSOR
			if (this->connectionkit_sensor_) { this->connectionkit_sensor_->publish_state(true); }
#endif
		}
		connectionKit = ::millis();

		//ESP_LOGD(TAG, "SCK CMD Data, len=%d, cmd=%02x%02x", cmdlen, processingBuffer[5], processingBuffer[6]);
	}

	// IQ2020 -> Audio Module Request
	if (((processingBuffer[1] == 0x33) || (processingBuffer[1] == 0x1D)) && (processingBuffer[2] == 0x01) && (processingBuffer[4] == 0x40) && (cmdlen >= 8)) {
		// This is a command from IQ2020 to the audio module
		//ESP_LOGD(TAG, "Audio REQ Data, len=%d, cmd=%02x%02x", cmdlen, processingBuffer[5], processingBuffer[6]);
		audio_module_address = processingBuffer[1]; // There are two audio modules at 0x33 or 0x1D.

		int responded = 0;
		if ((processingBuffer[5] == 0x19) && (cmdlen >= 9)) {
			if ((processingBuffer[6] == 0x01) && (cmdlen == 9)) { // Audio controls
				if (processingBuffer[7] > 0) { setAudioButton(processingBuffer[7]); }
				switch (processingBuffer[7]) {
				case 1: ESP_LOGD(TAG, "AUDIO - PLAY"); break;
				case 2: ESP_LOGD(TAG, "AUDIO - PAUSE"); break;
				case 3: ESP_LOGD(TAG, "AUDIO - NEXT"); break;
				case 4: ESP_LOGD(TAG, "AUDIO - BACK"); break;
				}
			}
			else if ((processingBuffer[6] == 0x03) && (cmdlen == 9)) { // Audio source
#ifdef USE_IQ2020_SELECT
				setSelectState(SELECT_AUDIO_SOURCE, processingBuffer[7]);
#endif
			}
			else if ((processingBuffer[6] == 0x00) && (cmdlen == 14)) { // Audio settings
				// Power status is normally set from the Audio module response, but in emulation mode
				// there is no module to respond, so set it here from the request instead.
				// processingBuffer[7] == 0x01 -- On, 0x02 -- Off
				if (audio_emulation_) { setSwitchState(SWITCH_AUDIO_POWER, (int)(processingBuffer[7] == 0x1)); }
#ifdef USE_IQ2020_NUMBER
				ESP_LOGD(TAG, "AUDIO - Power=%d, Volume=%d, Treble=%d, Bass=%d, Balance=%d, Subwoofer=%d", processingBuffer[7], processingBuffer[8], processingBuffer[9], processingBuffer[10], processingBuffer[11], processingBuffer[12]);
				if (audio_module_address == 0x33) { // 0x33
					setNumberState(NUMBER_AUDIO_VOLUME, (processingBuffer[8] - 15) << 2);
				}
				else { // 0x1D
					setNumberState(NUMBER_AUDIO_VOLUME, (((int)processingBuffer[8]) * 100) / 40);
				}
				setNumberState(NUMBER_AUDIO_TREBLE, (signed char)(processingBuffer[9]));
				setNumberState(NUMBER_AUDIO_BASS, (signed char)(processingBuffer[10]));
				setNumberState(NUMBER_AUDIO_BALANCE, (signed char)(processingBuffer[11]));
				setNumberState(NUMBER_AUDIO_SUBWOOFER, processingBuffer[12]);
#endif
			}
			else if (processingBuffer[6] == 0x06) { // Song title
				int text_len = 2;
				char text[22];
				text[0] = 0x19;
				text[1] = 0x06;
#ifdef USE_IQ2020_TEXT
				if (g_iq2020_text[TEXT_SONG_TITLE] != NULL) {
					text_len += g_iq2020_text[TEXT_SONG_TITLE]->text_value.size();
					memcpy(text + 2, g_iq2020_text[TEXT_SONG_TITLE]->text_value.c_str(), text_len - 2);
				}
#endif
				if (audio_emulation_) {
					sendIQ2020Command(0x01, audio_module_address, 0x80, (unsigned char*)text, text_len);
				}
				responded = 1;
			}
			else if (processingBuffer[6] == 0x07) { // Artist name
				int text_len = 2;
				char text[22];
				text[0] = 0x19;
				text[1] = 0x07;
#ifdef USE_IQ2020_TEXT
				if (g_iq2020_text[TEXT_ARTIST_NAME] != NULL) {
					text_len += g_iq2020_text[TEXT_ARTIST_NAME]->text_value.size();
					memcpy(text + 2, g_iq2020_text[TEXT_ARTIST_NAME]->text_value.c_str(), text_len - 2);
				}
#endif
				if (audio_emulation_) {
					sendIQ2020Command(0x01, audio_module_address, 0x80, (unsigned char*)text, text_len);
				}
				responded = 1;
			}
		}

		// Audio emulation
		if (audio_emulation_ && (responded == 0)) {
			//ESP_LOGD(TAG, "AUDIO - Enumlate");
			// These numbers below are a complete guess, I need real ones.
			// They likely tell the IQ2020 controller what source inputs are available and other things.
			unsigned char cmd[] = { 0x19, 0x01, 0x00, 0x19, 0x00, 0x00, 0x00, 0x0B, 0x00, 0x04, 0x01, 0x00, 0x00 };
			//unsigned char cmd[] = { processingBuffer[5], processingBuffer[6] }; // Echo back the command with no data
			sendIQ2020Command(0x01, audio_module_address, 0x80, cmd, sizeof(cmd));
		}
	}

	// Audio Module -> IQ2020 Response
	if ((processingBuffer[1] == 0x01) && ((processingBuffer[2] == 0x33) || (processingBuffer[2] == 0x1D)) && (processingBuffer[4] == 0x80) && (cmdlen >= 8)) {
		// This is a response from the audio module to the IQ2020 -- Contains current status information
		// <-- 01 33 80 190102
		//ESP_LOGD(TAG, "Audio RES Data, len=%d, cmd=%02x%02x", cmdlen, processingBuffer[5], processingBuffer[6]);
		audio_module_address = processingBuffer[2]; // There are two audio modules at 0x33 or 0x1D.

		// Header for all audio commands, should always be set, but check just in case
		if (processingBuffer[5] == 0x19) {
			// This is purely used to report power status
			if ((processingBuffer[6] == 0x01) && (cmdlen == 9)) { // Audio power
				//          050607
				// 01 33 80 190102 -- 07: 0x1 == on, 0x2 == off
				setSwitchState(SWITCH_AUDIO_POWER, (int)(processingBuffer[7] == 0x1));
			}
			else if ((processingBuffer[6] == 0x00) && (cmdlen == 14)) { // Audio settings
				// These are currently processed as part of the REQ from IQ to Audio Module
				// TODO: Should they be processed here instead? That will likely effect the AM emulation
			}
		}
	}

	// Freshwater IQ Response
	if ((processingBuffer[2] == 0x37) && (processingBuffer[4] == 0x80) && (cmdlen == 36) && (processingBuffer[5] == 0x23) && (processingBuffer[6] == 0xD1)) {
		// This is a status command from Freshwater IQ
		if (got_iq_data < 5) { got_iq_data = 5; pollState(); }
		int iq_va = readCounterEx(processingBuffer, 7);  // Unknown raw field; nonzero values have been reported
		int iq_vb = readCounterEx(processingBuffer, 11); // Unknown raw field; nonzero values have been reported
		int iq_vc = readCounterEx(processingBuffer, 15); // Unknown value
		int iq_orp = readCounterEx(processingBuffer, 19); // ORP (Oxidation-Reduction Potential) in millivolts
		int iq_ve = readCounterEx(processingBuffer, 23); // Chlorine level
		int iq_vf = readCounterEx(processingBuffer, 27); // Ph Level
		int iq_vg = readCounterEx(processingBuffer, 31); // IQ measuring-sensor remaining hours; separate from salt-generator age.

#ifdef USE_SENSOR
		if (this->iq_va_sensor_) this->iq_va_sensor_->publish_state((float)iq_va);
		if (this->iq_vb_sensor_) this->iq_vb_sensor_->publish_state((float)iq_vb);
		if (this->iq_vc_sensor_) this->iq_vc_sensor_->publish_state((float)iq_vc);
		if (this->iq_orp_sensor_) this->iq_orp_sensor_->publish_state((float)iq_orp);
		if (this->iq_chlorine_sensor_) this->iq_chlorine_sensor_->publish_state(((float)iq_ve) / 10);
		if (this->iq_ph_sensor_) this->iq_ph_sensor_->publish_state(((float)iq_vf) / 10);
		if (this->iq_hoursleft_sensor_) this->iq_hoursleft_sensor_->publish_state((float)iq_vg);
#endif
	}

	// IQ2020 -> Salt System Request
	if (((processingBuffer[1] == 0x24) || (processingBuffer[1] == 0x29)) && (processingBuffer[2] == 0x01) && (processingBuffer[4] == 0x40) && (cmdlen == 21) && (processingBuffer[5] == 0x1E) && (processingBuffer[6] == 0x01)) {
		// This is a command from IQ2020 to the Salt System
		//ESP_LOGD(TAG, "Salt REQ Data, len=%d, cmd=%02x%02x", cmdlen, processingBuffer[5], processingBuffer[6]);
		salt_module_address = processingBuffer[1];
#ifdef USE_IQ2020_NUMBER
		if (processingBuffer[7] <= 10) { setNumberState(NUMBER_SALT_POWER, processingBuffer[7]); }
#endif

#ifdef USE_BINARY_SENSOR
		if (this->salt_boost_sensor_) {
			if (processingBuffer[11] == 1) { this->salt_boost_sensor_->publish_state(true); }
			if (processingBuffer[11] == 2) { this->salt_boost_sensor_->publish_state(false); }
		}
#endif

		// ACE emulation
		if (ace_emulation_ && (processingBuffer[1] == 0x24)) {
			if (processingBuffer[7] <= 10) {
				salt_power = processingBuffer[7];
#ifdef USE_IQ2020_NUMBER
				setNumberState(NUMBER_SALT_POWER, salt_power);
#endif
			}
			ESP_LOGD(TAG, "ACE Emulation, power = %d", processingBuffer[7]);
			if (processingBuffer[16] == 1) { /*if ((ace_flags & 8) == 0) { ace_flags += 8; } else { ace_flags -= 8; }*/ setAudioButton(6); } // Salt Test
			if (processingBuffer[11] == 1) { if ((ace_flags & 4) == 0) { ace_flags += 4; } setAudioButton(7); } // Salt Boost on
			if (processingBuffer[11] == 2) { if ((ace_flags & 4) != 0) { ace_flags -= 4; } setAudioButton(8); } // Salt Boost off

			setSwitchState(SWITCH_SALT_BOOST, ((ace_flags & 4) != 0));

			// ace_flags : 0x01 = Functioning, 0x04 = Boosting, 0x08 = Testing
			// ace_status : Upper 4 bits is level 0x0 = min, 0x4 = green, 0x8 = max. Lower 4 bits status = 0x08 = ok, 0x0F = error.
			//unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x38, 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x90 }; // 1/3 green
			//unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x10, 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0xA0 }; // Half Yellow
			//unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x80, 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x90 }; // All way down
			//unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x70, 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x90 }; // Mid Red
			//unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x7F, 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x90 }; // Max - Inspect Cell Check Salt
			unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, (unsigned char)((ace_status << 4) + 8), 0x00, 0x00, ace_flags, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x90 };
			sendIQ2020Command(0x01, 0x24, 0x80, cmd, sizeof(cmd));
		}
		else if (freshwater_emulation_ && (processingBuffer[1] == 0x29)) {
			if (processingBuffer[7] <= 10) {
				salt_power = processingBuffer[7];
#ifdef USE_IQ2020_NUMBER
				setNumberState(NUMBER_SALT_POWER, salt_power);
#endif
			}
			ESP_LOGD(TAG, "Freshwater Emulation, power = %d", processingBuffer[7]);
			unsigned char cmd[] = { 0x1E, 0x01, processingBuffer[7], 0x00, 0x30, 0x00, 0x00, 0x05, 0x00, 0x00, 0x8C, 0x1B, 0x00, 0x00, 0x50 };
			sendIQ2020Command(0x01, 0x29, 0x80, cmd, sizeof(cmd));
		}
	}

	// Salt System -> IQ2020 Response
	if ((processingBuffer[1] == 0x01) && ((processingBuffer[2] == 0x24) || (processingBuffer[2] == 0x29)) && (processingBuffer[4] == 0x80) && (cmdlen == 21) && (processingBuffer[5] == 0x1E) && (processingBuffer[6] == 0x01)) {
		// This is a reply command from the Salt System to the IQ2020
		//ESP_LOGD(TAG, "Salt RSP Data, len=%d, cmd=%02x%02x, power=%d", cmdlen, processingBuffer[5], processingBuffer[6], processingBuffer[7]);
		if ((processingBuffer[2] == 0x24) || (processingBuffer[2] == 0x29)) {
			salt_module_address = processingBuffer[2];
		}
		if ((processingBuffer[7] <= 10) && (salt_power != processingBuffer[7])) {
			salt_power = processingBuffer[7];
#ifdef USE_IQ2020_NUMBER
			setNumberState(NUMBER_SALT_POWER, salt_power);
#endif
		}
		int decoded_salt_content = processingBuffer[9];
		// Preserve legacy ACE behavior (0x24) while using freshwater salt decoding for 0x29.
		if (salt_module_address == 0x24) {
			decoded_salt_content = processingBuffer[9] >> 4;
		}
		if (salt_content != decoded_salt_content) {
			salt_content = decoded_salt_content;
#ifdef USE_SENSOR
			if (this->salt_content_sensor_) this->salt_content_sensor_->publish_state((float)salt_content);
#endif
#ifdef USE_TEXT_SENSOR
			if (this->salt_level_friendly_sensor_) this->salt_level_friendly_sensor_->publish_state(salt_level_friendly_text(salt_content));
#endif
		}
#ifdef USE_SENSOR
		if (this->salt_cartridge_age_days_sensor_) {
			const uint8_t cartridge_age_days = (salt_module_address == 0x29) ? processingBuffer[10] : processingBuffer[8];
			this->salt_cartridge_age_days_sensor_->publish_state((float) cartridge_age_days);
		}
		if (this->salt_days_since_manual_test_sensor_) {
			this->salt_days_since_manual_test_sensor_->publish_state((float) processingBuffer[8]);
		}
		if (this->salt_generation_hours_sensor_) {
			const uint16_t salt_generation_hours = (salt_module_address == 0x29)
				? (((uint16_t) processingBuffer[16] << 8) | processingBuffer[15])
				: processingBuffer[15];
			this->salt_generation_hours_sensor_->publish_state((float) salt_generation_hours);
		}
		if (this->salt_error_code_sensor_) {
			const uint16_t salt_error_code = ((uint16_t) processingBuffer[13] << 8) | processingBuffer[14];
			this->salt_error_code_sensor_->publish_state((float) salt_error_code);
		}
#endif
		// Preserve legacy ACE boost bit behavior (0x24) and freshwater MF-based behavior (0x29).
		if (salt_module_address == 0x24) {
			setSwitchState(SWITCH_SALT_BOOST, (processingBuffer[12] & 0x04) != 0);
		}
		else {
			setSwitchState(SWITCH_SALT_BOOST, processingBuffer[12] == 0x07);
		}
#ifdef USE_TEXT_SENSOR
		if (this->salt_module_status_sensor_) {
			if ((processingBuffer[19] & 0x40) != 0) {
				this->salt_module_status_sensor_->publish_state("idle");
			}
			else if ((processingBuffer[19] & 0x80) != 0) {
				this->salt_module_status_sensor_->publish_state("generating_chlorine");
			}
			else {
				this->salt_module_status_sensor_->publish_state("cleaning_cartridge");
			}
		}
#endif
	}

	// IQ2020 -> SPA connection kit Response
	if ((processingBuffer[1] == 0x1F) && (processingBuffer[2] == 0x01) && (processingBuffer[4] == 0x80)) {
		// This is response data going towards the SPA connection kit.
		//ESP_LOGD(TAG, "SCK RSP Data, len=%d, cmd=%02x%02x", cmdlen, processingBuffer[5], processingBuffer[6]);

		if ((cmdlen == 9) && (processingBuffer[5] == 0xE1) && (processingBuffer[6] == 0x02) && (processingBuffer[7] == 0x06)) {
			// Confirmation that the ACE/Freshwater salt system has changed state (not sure what state however)
#ifdef USE_IQ2020_NUMBER
			setNumberState(NUMBER_SALT_POWER, NOT_SET);
#endif
			setSwitchState(SWITCH_SALT_BOOST, NOT_SET);
		}

		if ((cmdlen == 9) && (processingBuffer[5] == 0x19) && (processingBuffer[6] == 0x00) && (processingBuffer[7] == 0x06)) {
			// Confirmation that the audio command was received
			setSwitchState(SWITCH_AUDIO_POWER, NOT_SET);
#ifdef USE_IQ2020_SELECT
			setSelectState(SELECT_AUDIO_SOURCE, NOT_SET);
#endif
		}

		if ((cmdlen == 19) && (processingBuffer[5] == 0x19) && (processingBuffer[6] == 0x01)) {
			if (got_audio_data < 5) { got_audio_data = 5; pollState(); }

			// Status of audio module
			setSwitchState(SWITCH_AUDIO_POWER, processingBuffer[7]); // Audio Power Status
#ifdef USE_IQ2020_SELECT
			setSelectState(SELECT_AUDIO_SOURCE, processingBuffer[14]); // Audio Source
#endif
#ifdef USE_IQ2020_NUMBER
			if (audio_module_address == 0x33) { // 0x33
				setNumberState(NUMBER_AUDIO_VOLUME, (processingBuffer[8] - 15) << 2);
			}
			else { // 0x1D
				setNumberState(NUMBER_AUDIO_VOLUME, (((int)processingBuffer[8]) * 100) / 40);
			}
			setNumberState(NUMBER_AUDIO_TREBLE, (signed char)processingBuffer[9]);
			setNumberState(NUMBER_AUDIO_BASS, (signed char)processingBuffer[10]);
			setNumberState(NUMBER_AUDIO_BALANCE, (signed char)processingBuffer[11]);
			setNumberState(NUMBER_AUDIO_SUBWOOFER, processingBuffer[12]);
#endif
		}

		if ((cmdlen == 26) && (processingBuffer[5] == 0x1E) && (processingBuffer[6] == 0x03)) {
			// Status of the Freshwater Salt System
			if (salt_power != processingBuffer[7]) {
				salt_power = processingBuffer[7];
#ifdef USE_IQ2020_NUMBER
				setNumberState(NUMBER_SALT_POWER, salt_power);
#endif
			}
		}

		if ((cmdlen == 10) && (processingBuffer[5] == 0x1D) && (processingBuffer[6] == 0x07)) {
			// Coolzone heat pump status: 1F 01 80 1D07 aabb (aa = mode, bb = compressor state).
			// This is processed whether the poll came from us or the official Spa Connection Kit.
			unsigned char cz_mode = processingBuffer[7];
			unsigned char cz_state = processingBuffer[8];

			if ((cz_mode == 0xFF) && (cz_state == 0xFF)) {
				// Coolzone heat pump is not installed.
				if (coolzone_present != 0) {
					coolzone_present = 0;
					ESP_LOGD(TAG, "Coolzone not installed");
				}
			}
			else {
				coolzone_present = 1;
				coolzone_mode = cz_mode;
				coolzone_state = cz_state;
				ESP_LOGD(TAG, "Coolzone mode=%d, state=%d", coolzone_mode, coolzone_state);
#ifdef USE_SENSOR
				if (this->coolzone_mode_raw_sensor_) this->coolzone_mode_raw_sensor_->publish_state((float)coolzone_mode);
				if (this->coolzone_state_raw_sensor_) this->coolzone_state_raw_sensor_->publish_state((float)coolzone_state);
#endif
				if (coolzone_enabled_ && (g_iq2020_climate != NULL)) {
					g_iq2020_climate->updateCoolzone(coolzone_mode, climateActionCode());
				}
			}
		}

		if ((cmdlen == 9) && (processingBuffer[5] == 0x17) && (processingBuffer[6] == 0x02) && (processingBuffer[7] == 0x06)) {
			// Confirmation that the pending light command was received
			setSwitchState(SWITCH_LIGHTS, NOT_SET);
		}

		if (status_reads_ && (cmdlen == 9) && (processingBuffer[5] == 0x01) && (processingBuffer[6] == 0x05)) {
			direct_ready = processingBuffer[7] & 1;
		}
		if (status_reads_ && (cmdlen == 13) && (processingBuffer[5] == 0x01) && (processingBuffer[6] == 0x01)) {
			// Byte 9: 0x01 temperature lock, 0x02 spa lock, 0x04 jets, 0x10 clean cycle, 0x20 summer timer. Confirmed on a 2012 Sovereign.
			unsigned char flags = processingBuffer[9];
			setSwitchState(SWITCH_TEMPLOCK, flags & 0x01);
			setSwitchState(SWITCH_SPALOCK, (flags & 0x02) != 0);
			if (flags & 0x04) { setSwitchState(SWITCH_JETS1, 2); } // Full speed, same numbering as the 0B02 reply
			else if (switch_state[SWITCH_JETS1] != 1) { setSwitchState(SWITCH_JETS1, 0); } // 0B02 tells when medium speed ends
			setSwitchState(SWITCH_CLEANCYCLE, (flags & 0x10) != 0);
			setSwitchState(SWITCH_SUMMERTIMER, (flags & 0x20) != 0);
			direct_heat_raw = processingBuffer[11];
			int heating = (direct_heat_raw != 0) ? 1 : 0;
			if (temp_action != heating) {
				temp_action = heating;
				if (current_temp != NOT_SET) { directClimate(); }
			}
		}
		if (status_reads_ && (cmdlen == 16) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x2F) && (processingBuffer[10] == processingBuffer[14]) && ((processingBuffer[10] == 'C') || (processingBuffer[10] == 'F'))) {
			// "375C380C": set point 37.5, water 38.0. Fahrenheit is not tested on an older board, newer ones send "101F102F".
			bool celsius = (processingBuffer[10] == 'C');
			char t1[4] = { (char)processingBuffer[7], (char)processingBuffer[8], (char)processingBuffer[9], 0 };
			char t2[4] = { (char)processingBuffer[11], (char)processingBuffer[12], (char)processingBuffer[13], 0 };
			float v1 = strtof(t1, nullptr), v2 = strtof(t2, nullptr);
			if (celsius) { v1 /= 10.0f; v2 /= 10.0f; }
			if (celsius ? ((v1 >= 20) && (v1 <= 45) && (v2 >= 1) && (v2 <= 60)) : ((v1 >= 68) && (v1 <= 113) && (v2 >= 34) && (v2 <= 140))) {
				if (celsius != temp_celsius) { temp_celsius = celsius; direct_goal = NOT_SET; }
				directTemps(v1, v2);
			}
		}
		if (status_reads_ && (cmdlen == 12) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x11) && ((processingBuffer[10] == 'C') || (processingBuffer[10] == 'F'))) {
			bool celsius = (processingBuffer[10] == 'C');
			char t3[4] = { (char)processingBuffer[7], (char)processingBuffer[8], (char)processingBuffer[9], 0 };
			float v3 = strtof(t3, nullptr);
			if (celsius) { v3 /= 10.0f; }
			if (celsius ? ((v3 >= 1) && (v3 <= 80)) : ((v3 >= 34) && (v3 <= 176))) {
#ifdef USE_SENSOR
				esphome::sensor::Sensor *outlet_sensor = celsius ? this->outlet_c_temp_sensor_ : this->outlet_f_temp_sensor_;
				if ((v3 != outlet_temp) && (outlet_sensor != nullptr)) { outlet_sensor->publish_state(v3); }
#endif
				outlet_temp = v3;
			}
		}
#ifdef USE_SENSOR
		if (status_reads_ && (cmdlen == 12) && (processingBuffer[5] == 0x0B)) {
			// Counters, 32 bit little-endian. Register 0x11 has the same length but holds text, it is handled above.
			esphome::sensor::Sensor *counter = directCounterSensor(processingBuffer[6]);
			if (counter != nullptr) { counter->publish_state(readCounter(processingBuffer, 7)); }
		}
#endif

		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x1D)) {
			// Confirmation that the pending spa lock command was received, includes new state
			setSwitchState(SWITCH_SPALOCK, (processingBuffer[7] & 1));
		}

		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x1E)) {
			// Confirmation that the pending temp lock command was received, includes new state
			setSwitchState(SWITCH_TEMPLOCK, (processingBuffer[7] & 1));
		}

		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x1F)) {
			// Confirmation that the pending cleaning cycle command was received, includes new state
			setSwitchState(SWITCH_CLEANCYCLE, (processingBuffer[7] & 1));
		}

		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x1C)) {
			// Confirmation that the pending summer timer command was received, includes new state
			setSwitchState(SWITCH_SUMMERTIMER, (processingBuffer[7] & 1));
		}

		if ((cmdlen == 13) && (processingBuffer[5] == 0x02) && (processingBuffer[6] == 0x41)) {
			// Filter settings reply, bit 0 of the flag byte is economy / sleep mode
			switch_pending[SWITCH_ECON] = NOT_SET;
			setSwitchState(SWITCH_ECON, (processingBuffer[11] & 1));
		}

#ifdef USE_IQ2020_NUMBER
		if ((cmdlen == 13) && (processingBuffer[5] == 0x02) && (processingBuffer[6] == 0x41)) {
			// Filter cycle settings, includes the current F1 and F2 lengths in minutes
			number_pending[NUMBER_FILTER1_LENGTH] = NOT_SET;
			number_pending[NUMBER_FILTER2_LENGTH] = NOT_SET;
			setNumberState(NUMBER_FILTER1_LENGTH, processingBuffer[7] + (processingBuffer[8] << 8));
			setNumberState(NUMBER_FILTER2_LENGTH, processingBuffer[9] + (processingBuffer[10] << 8));
		}
#endif

		// Confirmation that a Jets command was received which includes new state
		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] >= 0x02) && (processingBuffer[6] <= 0x05)) {
			setSwitchState(processingBuffer[6] + 3, processingBuffer[7]);
		}

		// Same for the blower
		if ((cmdlen == 9) && (processingBuffer[5] == 0x0B) && (processingBuffer[6] == 0x07)) {
			setSwitchState(SWITCH_BLOWER, processingBuffer[7]);
		}

		if ((cmdlen == 28) && (processingBuffer[5] == 0x17) && (processingBuffer[6] == 0x05)) {
			// This is an update on the status of the spa lights (enabled, intensity, color)
			setSwitchState(SWITCH_LIGHTS, (processingBuffer[24] & 1));
#ifdef USE_SENSOR
			if (this->lights_intensity_underwater_sensor_) this->lights_intensity_underwater_sensor_->publish_state((float)processingBuffer[8]);
			if (this->lights_intensity_bartop_sensor_) this->lights_intensity_bartop_sensor_->publish_state((float)processingBuffer[9]);
			if (this->lights_intensity_pillow_sensor_) this->lights_intensity_pillow_sensor_->publish_state((float)processingBuffer[10]);
			if (this->lights_intensity_exterior_sensor_) this->lights_intensity_exterior_sensor_->publish_state((float)processingBuffer[11]);
			if (this->lights_main_loop_speed_sensor_) this->lights_main_loop_speed_sensor_->publish_state((float)processingBuffer[16]);
			if (this->lights_color_underwater_sensor_) this->lights_color_underwater_sensor_->publish_state((float)processingBuffer[20]);
			if (this->lights_color_bartop_sensor_) this->lights_color_bartop_sensor_->publish_state((float)processingBuffer[21]);
			if (this->lights_color_pillow_sensor_) this->lights_color_pillow_sensor_->publish_state((float)processingBuffer[22]);
			if (this->lights_color_exterior_sensor_) this->lights_color_exterior_sensor_->publish_state((float)processingBuffer[23]);
#endif

#ifdef USE_IQ2020_NUMBER
			for (int i = 0; i < 4; i++) {
				int val = processingBuffer[8 + i];
				if ((number_pending[NUMBER_LIGHTS1_INTENSITY + i] != NOT_SET) && (val != number_pending[NUMBER_LIGHTS1_INTENSITY + i])) {
					number_state[NUMBER_LIGHTS1_INTENSITY + i] = val;
					numberAction(NUMBER_LIGHTS1_INTENSITY + i, number_pending[i]);
				}
				else {
					setNumberState(NUMBER_LIGHTS1_INTENSITY + i, val);
				}
			}
#endif

#ifdef USE_IQ2020_SELECT
			// Record the color cycle state of each light zone.
			for (int i = 0; i < 4; i++) {
				int on = (processingBuffer[12 + i] != 0);
				int raw = processingBuffer[20 + i];
				// Stopping a running cycle freezes whatever color is showing, while the color byte keeps the
				// cycle's base color. Remember that until a color is selected again.
				if (lights_cycle_on[i] && !on) { lights_cycle_frozen[i] = 1; }
				else if (on || ((raw >= 1) && (raw <= 7) && (raw != lights_color_raw[i]))) { lights_cycle_frozen[i] = 0; }
				lights_cycle_on[i] = on;
				lights_cycle_speed[i] = processingBuffer[16 + i];
				lights_color_raw[i] = raw;
			}

			// A cycle speed above "Off" with no cycle running starts the cycle on the first configured light zone.
			if ((select_pending[SELECT_LIGHTS_CYCLE_SPEED] != NOT_SET) && (select_pending[SELECT_LIGHTS_CYCLE_SPEED] > 0)) {
				int running = 0;
				for (int i = 0; i < 4; i++) { if (lights_cycle_on[i] || (lights_cycle_request[i] != 0)) running = 1; }
				if (!running) {
					for (int i = 0; i < 4; i++) {
						if ((g_iq2020_select[i + 1] != NULL) && (g_iq2020_select[i + 1]->traits.get_options().size() >= 8)) {
							lights_cycle_request[i] = 1;
							break;
						}
					}
				}
			}

			// Move each light zone's cycle toward its target speed, one step per status update.
			// Speed 0 stops the cycle and holds the current color. Some controllers ignore the
			// "cycle" color command (0x08) and only start the cycle with the "faster" command (0x07).
			{
				int changes = 0;
				int target = (select_pending[SELECT_LIGHTS_CYCLE_SPEED] != NOT_SET) ? select_pending[SELECT_LIGHTS_CYCLE_SPEED] : select_state[SELECT_LIGHTS_CYCLE_SPEED];
				if ((target == NOT_SET) || (target < 0) || (target > 3)) target = 2;
				for (int i = 0; i < 4; i++) {
					int want;
					if (lights_cycle_request[i] == 1) { want = (target > 0) ? target : 2; }
					else if (lights_cycle_request[i] == -1) { want = 0; }
					else if (lights_cycle_on[i] && (select_pending[SELECT_LIGHTS_CYCLE_SPEED] != NOT_SET)) { want = target; }
					else continue;
					int current = lights_cycle_on[i] ? lights_cycle_speed[i] : 0;
					if (current == want) { lights_cycle_request[i] = 0; continue; }
					unsigned char cmd[] = { 0x17, 0x02, (unsigned char)i, (unsigned char)((current < want) ? 0x07 : 0x06) };
					sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Faster (0x07) or slower (0x06) cycle
					next_poll = ::millis() + 300;
					changes++;
				}
				if ((changes == 0) && (select_pending[SELECT_LIGHTS_CYCLE_SPEED] != NOT_SET)) { select_pending[SELECT_LIGHTS_CYCLE_SPEED] = NOT_SET; }
			}

			// Cycle requests use the reported speed as their target; do not replace it with an intermediate speed.
			bool cycle_pending = false;
			for (int i = 0; i < 4; i++) { if (lights_cycle_request[i] != 0) { cycle_pending = true; } }
			if ((select_pending[SELECT_LIGHTS_CYCLE_SPEED] == NOT_SET) && !cycle_pending) {
				// Report the cycle speed of the first light zone with a running cycle, 0 if none.
				int speed = 0;
				for (int i = 3; i >= 0; i--) { if (lights_cycle_on[i]) { speed = lights_cycle_speed[i]; } }
				setSelectState(SELECT_LIGHTS_CYCLE_SPEED, speed);
			}

			for (int i = SELECT_LIGHTS1_COLOR; i <= SELECT_LIGHTS4_COLOR; i++) {
				int zone = i - 1;
				int raw = lights_color_raw[zone];
				// 8 = cycle running, 1-7 = solid color, LIGHTS_COLOR_CYCLE_OFF = cycle stopped on the cycle (8) or cycle off (0) slot.
				int val = lights_cycle_on[zone] ? 8 : (((raw == 0) || (raw == 8) || lights_cycle_frozen[zone]) ? LIGHTS_COLOR_CYCLE_OFF : raw);
				if (lights_cycle_request[zone] != 0) continue; // Cycle change in progress
				if ((select_pending[i] != NOT_SET) && (val != select_pending[i])) {
					select_state[i] = val;
					selectAction(i, select_pending[i]);
				}
				else {
					select_pending[i] = NOT_SET;
					setSelectState(i, val);
				}
			}
#endif
		}

		if ((cmdlen > 10) && (processingBuffer[5] == 0x01) && (processingBuffer[6] == 0x00)) {
			// Version string
			processingBuffer[cmdlen - 1] = 0;
			std::string vstr((char*)(processingBuffer + 7));
			if (!vstr.empty() && (processingBuffer[7] < 0x20)) {
				// Older boards answer with digits instead of text: 01 09 07 00 00 is v1.97
				char digits[12];
				snprintf(digits, sizeof(digits), "%d.%d%d", processingBuffer[7], processingBuffer[8], processingBuffer[9]);
				vstr = digits;
			}
			versionstr = vstr;
			version_polling_done = true;
#ifdef USE_TEXT_SENSOR
			if (this->version_sensor_) this->version_sensor_->publish_state(versionstr);
#endif
			ESP_LOGD(TAG, "Version: %s", versionstr.c_str());
			pollState();
		}

		if ((pending_temp != NOT_SET) && (cmdlen == 9) && (processingBuffer[5] == 0x01) && (processingBuffer[6] == 0x09) && (processingBuffer[7] == 0x06)) {
			// Confirmation that the pending temperature change command was received
			target_temp = pending_temp_cmd;
			if (pending_temp == pending_temp_cmd) { pending_temp = NOT_SET; pending_temp_retry = 0; }
			pending_temp = NOT_SET;
			pending_temp_cmd = NOT_SET;
			ESP_LOGD(TAG, "Temp Set Confirmation, Target Temp: %.1f", target_temp);
#ifdef USE_SENSOR
			if (temp_celsius) {
				if (this->target_c_temp_sensor_) this->target_c_temp_sensor_->publish_state(target_temp);
			}
			else {
				if (this->target_f_temp_sensor_) this->target_f_temp_sensor_->publish_state(target_temp);
			}
#endif
			if (g_iq2020_climate != NULL) {
				if (temp_celsius) { g_iq2020_climate->updateTempsC(target_temp, current_temp, climateActionCode()); }
				else { g_iq2020_climate->updateTempsF(target_temp, current_temp, climateActionCode()); }
			}
			next_poll = ::millis() + 5000; // Perform state polling in the next 5 seconds to update heater status.
		}

		if (((cmdlen == 140) && (processingBuffer[5] == 0x02) && (processingBuffer[6] == 0x56)) || ((cmdlen == 123) && (processingBuffer[5] == 0x02) && (processingBuffer[6] == 0x55))) {
			// This is the main status data (jets, temperature)
#ifdef USE_IQ2020_SELECT
			if ((!versionstr.empty() || version_polling_done) && ((select_state[SELECT_AUDIO_SOURCE] != NOT_SET) || (got_audio_data > 3))) { next_poll = ::millis() + (this->polling_rate_ * 1000); } // Next poll
#else
			if (!versionstr.empty() || version_polling_done) { next_poll = ::millis() + (this->polling_rate_ * 1000); } // Next poll
#endif

			// Poll the coolzone heat pump right after our own status poll. When the official Spa Connection
			// Kit is present (connectionKit > 1) it already polls the coolzone, so we stay silent and just
			// listen to the responses to avoid adding needless RS485 bus traffic.
			if (coolzone_enabled_ && (connectionKit <= 1) && (coolzone_present != 0)) {
				unsigned char coolzonePollCmd[] = { 0x1D, 0x07, 0xFF };
				sendIQ2020Command(0x01, 0x1F, 0x40, coolzonePollCmd, sizeof(coolzonePollCmd)); // Poll coolzone state
			}

			// Read state flags
			unsigned char flags1 = processingBuffer[8];
			unsigned char flags2 = processingBuffer[9];
			unsigned char flags3 = processingBuffer[10];
			setSwitchState(SWITCH_TEMPLOCK, flags2 & 0x01);
			setSwitchState(SWITCH_SPALOCK, (flags2 & 0x02) != 0);
			setSwitchState(SWITCH_CLEANCYCLE, (flags2 & 0x10) != 0);
			setSwitchState(SWITCH_SUMMERTIMER, (flags2 & 0x20) != 0);

#ifdef USE_BINARY_SENSOR
			if (this->status_state1_) {
				this->status_state1_->publish_state((flags1 & 0x08) != 0);
			}
			if (this->salt_confirmed_sensor_) {
				this->salt_confirmed_sensor_->publish_state((flags2 & 0x40) != 0);
			}
			if (this->status_state2_) {
				this->status_state2_->publish_state((flags3 & 0x04) != 0);
			}
#endif

			// Water heater status
			float heaterActive = (processingBuffer[110] + (processingBuffer[111] << 8));

			// Update JETS status. I don't currently know all of the JET status flags.
			int jetState = 0; // JETS1 OFF
			if (flags3 & 0x01) { jetState = 1; } // JETS1 MEDIUM
			if (flags2 & 0x04) { jetState = 2; } // JETS1 FULL
			setSwitchState(SWITCH_JETS1, jetState);

			jetState = 0; // JETS2 OFF
			if (flags3 & 0x02) { jetState = 1; } // JETS2 MEDIUM
			if (flags2 & 0x08) { jetState = 2; } // JETS2 FULL
			setSwitchState(SWITCH_JETS2, jetState);

			// Read temperatures
			float _target_temp = 0, _current_temp = 0;
			if (processingBuffer[93] == 'F') { // Fahrenheit
				temp_celsius = false;

				// Parse target temperature from fixed position (handles leading space for <100°F)
				char target_temp_str[8];
				memcpy(target_temp_str, &processingBuffer[90], 6);
				target_temp_str[6] = '\0';
				_target_temp = strtof(target_temp_str, nullptr);
				if (std::isnan(_target_temp)) _target_temp = 0.0f;

				// Parse current temperature from fixed position (handles leading space for <100°F)
				char current_temp_str[8];
				memcpy(current_temp_str, &processingBuffer[94], 6);
				current_temp_str[6] = '\0';
				_current_temp = strtof(current_temp_str, nullptr);
				if (std::isnan(_current_temp)) _current_temp = 0.0f;

				// Parse outlet temperature from fixed position
				char outlet_temp_str[8];
				memcpy(outlet_temp_str, &processingBuffer[36], 6);
				outlet_temp_str[6] = '\0';
				outlet_temp = strtof(outlet_temp_str, nullptr);
				if (std::isnan(outlet_temp)) outlet_temp = 0.0f;
			}
			else if (processingBuffer[92] == '.') { // Celcius
				temp_celsius = true;

				// Parse target temperature from fixed position (handles leading space for <10°C)
				char target_temp_str[8];
				memcpy(target_temp_str, &processingBuffer[90], 4);
				target_temp_str[5] = '\0';
				_target_temp = strtof(target_temp_str, nullptr);
				if (std::isnan(_target_temp)) _target_temp = 0.0f;

				// Parse current temperature from fixed position (handles leading space for <10°C)
				char current_temp_str[8];
				memcpy(current_temp_str, &processingBuffer[94], 4);
				current_temp_str[5] = '\0';
				_current_temp = strtof(current_temp_str, nullptr);
				if (std::isnan(_current_temp)) _current_temp = 0.0f;

				// Parse outlet temperature from fixed position
				char outlet_temp_str[8];
				memcpy(outlet_temp_str, &processingBuffer[36], 4);
				outlet_temp_str[5] = '\0';
				outlet_temp = strtof(outlet_temp_str, nullptr);
				if (std::isnan(outlet_temp)) outlet_temp = 0.0f;
			}
			ESP_LOGD(TAG, "Reported Current Temp: %.1f, Target Temp: %.1f, Outlet Temp: %.1f", _current_temp, _target_temp, outlet_temp);

			// Publish the temperature values even if they don't change.
			if ((_target_temp != target_temp) || (_current_temp != current_temp) || (temp_action != (heaterActive != 0))) {
				target_temp = _target_temp;
				current_temp = _current_temp;
				temp_action = (heaterActive != 0);
				if (g_iq2020_climate != NULL) {
					if (temp_celsius) { g_iq2020_climate->updateTempsC(target_temp, current_temp, climateActionCode()); }
					else { g_iq2020_climate->updateTempsF(target_temp, current_temp, climateActionCode()); }
				}
				ESP_LOGD(TAG, "Changed Current Temp: %.1f, Target Temp: %.1f, Action: %d", current_temp, target_temp, temp_action);
			}

			if (cmdlen == 140) {
				// Economy and filter controls do not depend on numeric sensors being configured.
				setSwitchState(SWITCH_ECON, (processingBuffer[127] & 1));
#ifdef USE_IQ2020_NUMBER
				setNumberState(NUMBER_FILTER1_LENGTH, processingBuffer[123] + (processingBuffer[124] << 8));
				setNumberState(NUMBER_FILTER2_LENGTH, processingBuffer[125] + (processingBuffer[126] << 8));
#endif
			}

#ifdef USE_SENSOR
			// Temperature sensors
			if (temp_celsius) {
				if (this->target_c_temp_sensor_) this->target_c_temp_sensor_->publish_state(target_temp);
				if (this->current_c_temp_sensor_) this->current_c_temp_sensor_->publish_state(current_temp);
				if (this->outlet_c_temp_sensor_) this->outlet_c_temp_sensor_->publish_state(outlet_temp);
			}
			else {
				if (this->target_f_temp_sensor_) this->target_f_temp_sensor_->publish_state(target_temp);
				if (this->current_f_temp_sensor_) this->current_f_temp_sensor_->publish_state(current_temp);
				if (this->outlet_f_temp_sensor_) this->outlet_f_temp_sensor_->publish_state(outlet_temp);
			}

			// Runtime sensors
			if (this->heater_total_runtime_sensor_) this->heater_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 40));
			if (this->jets1_total_runtime_sensor_) this->jets1_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 44));
			if (this->lifetime_runtime_sensor_) this->lifetime_runtime_sensor_->publish_state(readCounter(processingBuffer, 48));
			if (this->power_on_counter_sensor_) this->power_on_counter_sensor_->publish_state(readCounter(processingBuffer, 52));
			if (this->jets2_total_runtime_sensor_) this->jets2_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 60));
			if (this->jets3_total_runtime_sensor_) this->jets3_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 64));
			if (this->lights_total_runtime_sensor_) this->lights_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 72));
			if (this->circ_pump_total_runtime_sensor_) this->circ_pump_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 78));
			if (this->jet1_low_total_runtime_sensor_) this->jet1_low_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 82));
			if (this->jet2_low_total_runtime_sensor_) this->jet2_low_total_runtime_sensor_->publish_state(readCounter(processingBuffer, 86));

			// Voltage sensors
			int voltage_l1 = (processingBuffer[98] + (processingBuffer[99] << 8));
			int voltage_heater = (processingBuffer[100] + (processingBuffer[101] << 8));
			int voltage_l2 = (processingBuffer[102] + (processingBuffer[103] << 8));
			if (this->voltage_l1_sensor_) this->voltage_l1_sensor_->publish_state((float)voltage_l1);
			if (this->voltage_heater_sensor_) this->voltage_heater_sensor_->publish_state((float)voltage_heater);
			if (this->voltage_l2_sensor_) this->voltage_l2_sensor_->publish_state((float)voltage_l2);

			// Current sensors
			int current_l1 = (processingBuffer[106] + (processingBuffer[107] << 8));
			int current_heater = (processingBuffer[108] + (processingBuffer[109] << 8));
			int current_l2 = (processingBuffer[110] + (processingBuffer[111] << 8));
			if (this->current_l1_sensor_) this->current_l1_sensor_->publish_state((float)current_l1);
			if (this->current_heater_sensor_) this->current_heater_sensor_->publish_state((float)current_heater);
			if (this->current_l2_sensor_) this->current_l2_sensor_->publish_state((float)current_l2);

			// Power sensors
			if (this->power_l1_sensor_) {
				int power_l1 = (processingBuffer[114] + (processingBuffer[115] << 8));
				if ((power_l1 == 0) && (current_l1 != 0) && (voltage_l1 != 0)) { power_l1 = current_l1 * voltage_l1; } // If there is now power sensor, use volts * amps.
				this->power_l1_sensor_->publish_state((float)power_l1);
			}
			if (this->power_heater_sensor_) {
				int power_heater = (processingBuffer[116] + (processingBuffer[117] << 8));
				if ((power_heater == 0) && (current_heater != 0) && (voltage_heater != 0)) { power_heater = current_heater * voltage_heater; } // If there is now power sensor, use volts * amps.
				this->power_heater_sensor_->publish_state((float)power_heater);
			}
			if (this->power_l2_sensor_) {
				int power_l2 = (processingBuffer[118] + (processingBuffer[119] << 8));
				if ((power_l2 == 0) && (current_l2 != 0) && (voltage_l2 != 0)) { power_l2 = current_l2 * voltage_l2; } // If there is now power sensor, use volts * amps.
				this->power_l2_sensor_->publish_state((float)power_l2);
			}

			// Misc sensors
			if (cmdlen == 140) {
				if (this->pcb_f_temperature_sensor_) this->pcb_f_temperature_sensor_->publish_state((float)processingBuffer[128]);
				if (this->pcb_c_temperature_sensor_) this->pcb_c_temperature_sensor_->publish_state((float)esphome::fahrenheit_to_celsius((float)processingBuffer[128]));

				// Read the real time clock, for example:
				//   00312111 - Time hh:mm:ss, 17:33:49
				//   0100EA07 - Date, 1-1-2026
				int seconds = processingBuffer[131];
				int minutes = processingBuffer[132];
				int hours = processingBuffer[133];
				int day = processingBuffer[134];
				// old_clock_ = true: month is 0-11, need to add 1 for display
				// old_clock_ = false (default): month is already 1-12, use as-is
				int month = old_clock_ ? (processingBuffer[135] + 1) : processingBuffer[135];
				int year = processingBuffer[136] + (processingBuffer[137] << 8);

				// Format and publish RTC datetime in ISO 8601 format
#ifdef USE_TEXT_SENSOR
				if (this->rtc_datetime_sensor_) {
					char datetime_str[32];
					snprintf(datetime_str, sizeof(datetime_str), "%04d-%02d-%02d %02d:%02d:%02d",
						year, month, day, hours, minutes, seconds);
					this->rtc_datetime_sensor_->publish_state(datetime_str);
				}
#endif

				// Numeric sensors use float32; Unix epochs have coarse precision. Prefer rtc_datetime for seconds.
#ifdef USE_SENSOR
				if (this->rtc_timestamp_sensor_) {
					// Unix timestamp calculation using 64-bit time_t
					// Note: This doesn't account for leap seconds, but is accurate enough for most purposes
					struct tm timeinfo = {};
					timeinfo.tm_year = year - 1900;  // tm_year is years since 1900
					timeinfo.tm_mon = month - 1;     // tm_mon is 0-11 (month is already converted to 1-12 above)
					timeinfo.tm_mday = day;
					timeinfo.tm_hour = hours;
					timeinfo.tm_min = minutes;
					timeinfo.tm_sec = seconds;
					timeinfo.tm_isdst = -1;          // Let mktime determine DST
					time_t timestamp = mktime(&timeinfo);
					// publish_state accepts float; a double cast cannot recover precision.
					this->rtc_timestamp_sensor_->publish_state(static_cast<float>(timestamp));
				}
#endif
			}
			if (this->salt_content_sensor_ && (salt_content >= 0)) this->salt_content_sensor_->publish_state((float)salt_content);
			if (this->lights_intensity_sensor_) this->lights_intensity_sensor_->publish_state((float)(flags3 >> 4));

			int logo_lights = 0;
			if (processingBuffer[16] == 0x02) logo_lights = 1; // Power on
			if (processingBuffer[16] == 0x0A) logo_lights = 2; // Power & ready on
			if (processingBuffer[16] == 0x06) logo_lights = 3; // Ready flash
			if (processingBuffer[16] == 0x09) logo_lights = 4; // Power flash
			if (processingBuffer[16] == 0x05) logo_lights = 5; // Power and ready flash
			if ((processingBuffer[16] & 0x20) == 0x20) logo_lights = 6; // Power & ready alternate
			if ((processingBuffer[16] & 0x1C) == 0x10) logo_lights = 7; // Power & ready salt error
			if (processingBuffer[16] == 0x16) logo_lights = 8; // Salt system reminder
			if (this->logo_lights_sensor_) this->logo_lights_sensor_->publish_state(logo_lights);
			if (this->logo_lights_raw_sensor_) this->logo_lights_raw_sensor_->publish_state((float)processingBuffer[16]);
#endif

			if (pending_temp != NOT_SET) {
				if (pending_temp == target_temp) {
					pending_temp = NOT_SET;
				}
				else {
					if (pending_temp_retry > 0) { // Try to adjust the temperature again
						unsigned char deltaSteps = ((temp_celsius ? 2 : 1) * (pending_temp - target_temp));
						ESP_LOGD(TAG, "Retry setTempAction: new=%f, target=%f, deltasteps=%d", pending_temp, target_temp, deltaSteps);
						if (deltaSteps != 0) {
							unsigned char changeTempCmd[] = { 0x01, 0x09, 0xFF, deltaSteps };
							sendIQ2020Command(0x01, 0x1F, 0x40, changeTempCmd, 4); // Adjust temp
							pending_temp_retry--;
						}
						else {
							pending_temp = NOT_SET;
						}
					}
					else {
						pending_temp = NOT_SET; // Give up
					}
				}
			}

			if (connectionKit <= 1) {
				// Poll lights state
				unsigned char lightPollCmd[] = { 0x17, 0x05 };
				sendIQ2020Command(0x01, 0x1F, 0x40, lightPollCmd, 2);
			}
		}
	}

	// Lights module (0x20) -> IQ2020 response. Seen for our own requests and for the ones the IQ2020 makes itself.
	if (module_lights_ && (processingBuffer[1] == 0x01) && (processingBuffer[2] == 0x20) && (processingBuffer[4] == 0x80) && (cmdlen == 12) && (processingBuffer[5] == 0x17)) {
		directLightsReply(processingBuffer[6], processingBuffer + 7);
	}

	return cmdlen;
}

void IQ2020Component::setTime(int hour, int minute, int second, int year, int month, int day) {
	ESP_LOGD(TAG, "setTime, time(h:m:s) = %d:%d:%d, date(y:m:d) = %d:%d:%d", hour, minute, second, year, month, day);
	// old_clock_ = true: hot tub expects month 0-11, subtract 1 from the provided 1-12 month
	// old_clock_ = false (default): hot tub expects month 1-12, use as-is
	unsigned char monthValue = old_clock_ ? (unsigned char)(month - 1) : (unsigned char)month;
	unsigned char setTimeCmd[] = { 0x02, 0x4C, (unsigned char)second, (unsigned char)minute, (unsigned char)hour, (unsigned char)day, monthValue, (unsigned char)(year & 0xFF), (unsigned char)(year >> 8) };
	sendIQ2020Command(0x01, 0x1F, 0x40, setTimeCmd, 9);
}

void IQ2020Component::sendIQ2020Command(unsigned char dst, unsigned char src, unsigned char op, unsigned char* data, int len) {
	if (!active_) return; // If not active, don't send anything
	if (len + 5 > IQ2020OUTBUFLEN) {
		ESP_LOGE(TAG, "IQ2020 Command too large: %d > %d (dst:%02x src:%02x op:%02x)", (len + 5), IQ2020OUTBUFLEN, dst, src, op);
		return;
	}
	outboundBuffer[0] = 0x1C;
	outboundBuffer[1] = dst;
	outboundBuffer[2] = src;
	outboundBuffer[3] = len;
	outboundBuffer[4] = op;
	memcpy(outboundBuffer + 5, data, len);
	unsigned char checksum = 0; // Compute the checksum
	for (int i = 1; i < (len + 5); i++) { checksum += outboundBuffer[i]; }
	outboundBuffer[len + 5] = (checksum ^ 0xFF);
	if (this->flow_control_pin_ != nullptr) { this->flow_control_pin_->digital_write(true); }
	this->stream_->write_array(outboundBuffer, len + 6);
	this->stream_->flush();
	if (this->flow_control_pin_ != nullptr) { this->flow_control_pin_->digital_write(false); }
	//ESP_LOGD(TAG, "IQ2020 transmit, dst:%02x src:%02x op:%02x datalen:%d", outboundBuffer[1], outboundBuffer[2], outboundBuffer[4], outboundBuffer[3]);
}

void IQ2020Component::switchAction(unsigned int switchid, int state) {
	ESP_LOGD(TAG, "switchAction, switchid = %d, status = %d", switchid, state);
	switch (switchid) {
	case SWITCH_LIGHTS: { // Spa Lights Switch
		if (module_lights_) {
			for (int i = 0; i < 4; i++) { dl_int_target[i] = -1; }
			directQueue(0x20, 0x01, 0x17, 0x01, 0x04, (state != 0) ? 0x13 : 0x12); // All zones on/off
			break;
		}
		switch_pending[SWITCH_LIGHTS] = state;
		unsigned char cmd[] = { 0x17, 0x02, 0x04, (state != 0) ? (unsigned char)0x11 : (unsigned char)0x10, 0x00 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Turn on/off lights
		next_poll = ::millis() + 100;
		break;
	}
	case SWITCH_SPALOCK: { // Spa Lock Switch
		switch_pending[SWITCH_SPALOCK] = state;
		unsigned char cmd[] = { 0x0B, 0x1D, (state != 0) ? (unsigned char)0x02 : (unsigned char)0x01 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_TEMPLOCK: { // Temp Lock Switch
		switch_pending[SWITCH_TEMPLOCK] = state;
		unsigned char cmd[] = { 0x0B, 0x1E, (state != 0) ? (unsigned char)0x02 : (unsigned char)0x01 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_CLEANCYCLE: { // Clean Cycle Switch
		switch_pending[SWITCH_CLEANCYCLE] = state;
		unsigned char cmd[] = { 0x0B, 0x1F, (state != 0) ? (unsigned char)0x02 : (unsigned char)0x01 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_SUMMERTIMER: { // Summer Timer Switch
		switch_pending[SWITCH_SUMMERTIMER] = state;
		unsigned char cmd[] = { 0x0B, 0x1C, (state != 0) ? (unsigned char)0x02 : (unsigned char)0x01 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_ECON: { // Economy / sleep mode, flag bit 6 = write bit 0, filter lengths untouched (bit 7 clear)
		switch_pending[SWITCH_ECON] = state;
		unsigned char cmd[] = { 0x02, 0x41, 0x00, 0x00, 0x00, 0x00, (state != 0) ? (unsigned char)0x41 : (unsigned char)0x40 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_JETS1: // CMD 0x02 (Tested)
	case SWITCH_JETS2: // CMD 0x03 (Tested)
	case SWITCH_JETS3: // CMD 0x04 (I never testing this, but I assume this is the correct command)
	{
		if ((state < 0) || (state > 2)) break;
		switch_pending[switchid] = state; // 0 = OFF, 1 = MEDIUM, 2 = HIGH
		unsigned char cmd[] = { 0x0B, (unsigned char)(switchid - 3), (unsigned char)(state + 1) };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_BLOWER: // CMD 0x07 (Not tested, assumed to work like the jets)
	{
		if ((state < 0) || (state > 2)) break;
		switch_pending[SWITCH_BLOWER] = state;
		unsigned char cmd[] = { 0x0B, 0x07, (unsigned char)(state + 1) };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_SALT_BOOST: // ACE Boost
	{
		if (ace_emulation_)
		{   // ACE emulation
			if ((state == 0) && ((ace_flags & 4) != 0)) { ace_flags -= 4; }
			if ((state != 0) && ((ace_flags & 4) == 0)) { ace_flags += 4; }
			switch_state[switchid] = switch_pending[switchid] = state;
		}
		else
		{   // Control a real salt module (legacy ACE or freshwater salt)
			switch_pending[switchid] = state; // 0 = OFF, 1 = ON
			if (salt_module_address == 0x29) {
				unsigned char cmd[] = { 0x1E, 0x01, 0xFF, 0x02, 0xFF, 0xFF, (unsigned char)(state ? 0x01 : 0x02), 0x00, 0xFF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
				sendIQ2020Command(0x29, 0x01, 0x40, cmd, sizeof(cmd));
				next_poll = ::millis() + 100;
			}
			else {
				unsigned char cmd[] = { 0x1E, 0x02, 0x03, (unsigned char)(state ? 0x08 : 0x00), 0x00 };
				sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
			}
		}
		break;
	}
	case SWITCH_AUDIO_POWER: // Audio Power
	{
		switch_pending[switchid] = state; // 0 = OFF, 1 = ON
		unsigned char cmd[] = { 0x19, 0x00, 0x04, (unsigned char)(state ? 0x01 : 0x00), 0x00 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd));
		break;
	}
	case SWITCH_ACTIVE: // Active Mode
	{
		active_ = state;
		setSwitchState(SWITCH_ACTIVE, state);
		break;
	}
	default: { return; }
	}
	// If the command does not get confirmed, setup to try again
	next_retry_count += SWITCH_RETRY_COUNT;
	next_retry = ::millis() + SWITCH_RETRY_TIME;
}

#ifdef USE_IQ2020_SELECT
void IQ2020Component::selectAction(unsigned int selectid, int state) {
	ESP_LOGD(TAG, "selectAction, selectid = %d, state = %d", selectid, state);
	switch (selectid) {
	case SELECT_AUDIO_SOURCE: // Audio Source
	{
		select_pending[SELECT_AUDIO_SOURCE] = state;
		unsigned char cmd[] = { 0x19, 0x00, 0x03, (unsigned char)state, 0x00 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change audio source
		break;
	}
	case SELECT_LIGHTS_CYCLE_SPEED: // Lights cycle speed
	{
		if (module_lights_) {
			dl_spd_target = state;
			dl_spd_steps = 14;
			directQueue(0x20, 0x01, 0x17, 0x03, 0x04, 0x00); // The reply starts the steps
			return;
		}
		select_pending[selectid] = state;
		if (state == 0) {
			for (int i = 0; i < 4; i++) {
				if (lights_cycle_on[i] || (lights_cycle_request[i] == 1)) { lights_cycle_request[i] = -1; }
				if (select_pending[SELECT_LIGHTS1_COLOR + i] == 8) { select_pending[SELECT_LIGHTS1_COLOR + i] = NOT_SET; }
			}
		}
		next_poll = ::millis() + 100;
		return;
	}
	case SELECT_LIGHTS1_COLOR:
	case SELECT_LIGHTS2_COLOR:
	case SELECT_LIGHTS3_COLOR:
	case SELECT_LIGHTS4_COLOR:
	{
		if (module_lights_) {
			int z = selectid - SELECT_LIGHTS1_COLOR;
			if ((state == 8) && (dl_col[z] == 8) && (dl_spd[z] == 0)) {
				directQueue(0x20, 0x01, 0x17, 0x03, z, 0x07); // The cycle was stopped with speed "Off", start it again
				return;
			}
			dl_col_target[z] = (state == 9) ? 0 : state; // Option 9 is "cycle off" (raw 0), 1-7 colors, 8 cycle
			dl_col_steps[z] = 10;
			directQueue(0x20, 0x01, 0x17, 0x05, 0x04, 0x00); // The reply starts the steps
			return;
		}
		if (select_state[selectid] == NOT_SET) return;
		int zone = selectid - 1;
		select_pending[selectid] = state;
		if (state == 8) {
			if (select_pending[SELECT_LIGHTS_CYCLE_SPEED] == 0) { select_pending[SELECT_LIGHTS_CYCLE_SPEED] = NOT_SET; }
			// Start the color cycle. Send the "cycle" command for controllers that support it; the
			// status handler then uses "faster" (0x07) if the cycle has not started.
			if (!lights_cycle_on[zone] && (lights_color_raw[zone] != 8)) {
				unsigned char cmd[] = { 0x17, 0x02, (unsigned char)zone, 0x08 };
				sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Cycle
			}
			lights_cycle_request[zone] = 1;
			next_poll = ::millis() + 300;
			return;
		}
		if (state == LIGHTS_COLOR_CYCLE_OFF) {
			// Stop the color cycle and hold the current color.
			lights_cycle_request[zone] = lights_cycle_on[zone] ? -1 : 0;
			next_poll = ::millis() + 100;
			return;
		}
		// Solid color: stop a running cycle first, then step one color per status update.
		if (lights_cycle_on[zone]) { lights_cycle_request[zone] = -1; next_poll = ::millis() + 100; return; }
		int current = lights_color_raw[zone];
		if ((current == state) && !lights_cycle_frozen[zone]) return;
		// A frozen cycle shows another color than the color byte: step away from it, the next update steps back.
		lights_cycle_frozen[zone] = 0;
		if (current == state) {
			unsigned char cmd[] = { 0x17, 0x02, (unsigned char)zone, (unsigned char)((state < 7) ? 0x05 : 0x04) };
			sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Next or previous color
			next_poll = ::millis() + 300;
			return;
		}
		// Next/previous (0x05/0x04) step through colors 1-7. From the cycle slot (8) step back, from the cycle off slot (0) step forward.
		unsigned char dir = (current == 0) ? 0x05 : ((current == 8) ? 0x04 : ((current > state) ? 0x04 : 0x05));
		unsigned char cmd[] = { 0x17, 0x02, (unsigned char)zone, dir };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Previous or next color
		next_poll = ::millis() + 300;
		return; // Don't do the normal retry logic.
	}
	}
	// If the command does not get confirmed, setup to try again
	next_retry_count += SWITCH_RETRY_COUNT;
	next_retry = ::millis() + SWITCH_RETRY_TIME;
}
#endif

#ifdef USE_IQ2020_NUMBER
void IQ2020Component::numberAction(unsigned int numberid, int value) {
	ESP_LOGD(TAG, "numberAction, numberid = %d, value = %d", numberid, value);
	number_pending[numberid] = value;
	switch (numberid) {
	case NUMBER_AUDIO_VOLUME:
	{
		number_pending[NUMBER_AUDIO_VOLUME] = value;
		if (audio_module_address == 0x33) { // 0x33
			unsigned char cmd[] = { 0x19, 0x00, 0x01, (unsigned char)((value >> 2) + 15) };
			sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change volume
		}
		else { // 0x1D
			unsigned char cmd[] = { 0x19, 0x00, 0x01, (unsigned char)((value * 40) / 100) };
			sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change volume
		}
		break;
	}
	case NUMBER_AUDIO_TREBLE:
	{
		number_pending[NUMBER_AUDIO_TREBLE] = value;
		unsigned char cmd[] = { 0x19, 0x00, 0x05, (unsigned char)value };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change treble
		break;
	}
	case NUMBER_AUDIO_BASS:
	{
		number_pending[NUMBER_AUDIO_BASS] = value;
		unsigned char cmd[] = { 0x19, 0x00, 0x06, (unsigned char)value };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change bass
		break;
	}
	case NUMBER_AUDIO_BALANCE:
	{
		number_pending[NUMBER_AUDIO_BALANCE] = value;
		unsigned char cmd[] = { 0x19, 0x00, 0x07, (unsigned char)value };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change balance
		break;
	}
	case NUMBER_AUDIO_SUBWOOFER:
	{
		number_pending[NUMBER_AUDIO_SUBWOOFER] = value;
		unsigned char cmd[] = { 0x19, 0x00, 0x08, (unsigned char)value };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Change subwoofer
		break;
	}
	case NUMBER_SALT_POWER:
	{
		if (value < 1 || value > 10) return;
		number_pending[NUMBER_SALT_POWER] = value;
		if (salt_module_address == 0x29) {
			unsigned char cmd[] = { 0x1E, 0x01, (unsigned char)value, 0x02, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
			sendIQ2020Command(0x29, 0x01, 0x40, cmd, sizeof(cmd)); // Freshwater salt command
		}
		else {
			unsigned char cmd[] = { 0x1E, 0x02, 0x01, (unsigned char)value, 0x00 };
			sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Legacy ACE-style command
		}
		break;
	}
	case NUMBER_SALT_STATUS:
	{
		ace_status = value;
		break;
	}
	case NUMBER_FILTER1_LENGTH:
	case NUMBER_FILTER2_LENGTH:
	{
		// Both lengths are written together, so the other one must be known first
		int other = (numberid == NUMBER_FILTER1_LENGTH) ? NUMBER_FILTER2_LENGTH : NUMBER_FILTER1_LENGTH;
		int other_value = (number_pending[other] != NOT_SET) ? number_pending[other] : number_state[other];
		if ((other_value == NOT_SET) || (value < 0) || (value > 360)) { number_pending[numberid] = NOT_SET; return; }
		value = (value / 30) * 30;
		number_pending[numberid] = value;
		int f1 = (numberid == NUMBER_FILTER1_LENGTH) ? value : other_value;
		int f2 = (numberid == NUMBER_FILTER2_LENGTH) ? value : other_value;
		unsigned char cmd[] = { 0x02, 0x41, (unsigned char)(f1 & 0xFF), (unsigned char)(f1 >> 8), (unsigned char)(f2 & 0xFF), (unsigned char)(f2 >> 8), 0x80 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Set filter cycle lengths
		break;
	}
	case NUMBER_LIGHTS1_INTENSITY:
	case NUMBER_LIGHTS2_INTENSITY:
	case NUMBER_LIGHTS3_INTENSITY:
	case NUMBER_LIGHTS4_INTENSITY:
	{
		if (module_lights_) {
			int z = numberid - NUMBER_LIGHTS1_INTENSITY;
			if ((value < 0) || (value > 5)) return;
			dl_int_target[z] = value;
			dl_int_steps[z] = 8;
			directQueue(0x20, 0x01, 0x17, 0x01, 0x04, 0x00); // The reply starts the steps
			return;
		}
		// We have to move forward or back to get to the right intensity
		if (number_state[numberid] == NOT_SET) return;
		number_pending[numberid] = value;
		int current = number_state[numberid];
		int cmdsent = 0;
		while (current != value) {
			if (current > value) {
				//ESP_LOGD(TAG, "** MOVE BRIGHTNESS DOWN %d from %d to %d", selectid, current, number_pending[selectid]);
				unsigned char cmd[] = { 0x17, 0x02, (unsigned char)(numberid - NUMBER_LIGHTS1_INTENSITY), 0x02 };
				sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Less intensity
				cmdsent = 1;
				current--;
			}
			else if (current < value) {
				//ESP_LOGD(TAG, "** MOVE BRIGHTNESS UP %d from %d to %d", selectid, current, number_pending[selectid]);
				unsigned char cmd[] = { 0x17, 0x02, (unsigned char)(numberid - NUMBER_LIGHTS1_INTENSITY), 0x03 };
				sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // More intensity
				cmdsent = 1;
				current++;
			}
		}
		if (cmdsent == 1) { next_poll = ::millis() + 100; }
		return; // Don't do the normal retry logic.
	}
	}

	// If the command does not get confirmed, setup to try again
	next_retry_count += SWITCH_RETRY_COUNT;
	next_retry = ::millis() + SWITCH_RETRY_TIME;
}
#endif

#ifdef USE_IQ2020_BUTTON
void IQ2020Component::buttonAction(unsigned int buttonid) {
	unsigned char cmd[] = { 0x1E, 0x01, 0xFF, 0x02, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0x01, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	switch (buttonid) {
	case BUTTON_SALT_TEST:
		cmd[11] = 0x01; // FF 01 FF 01
		sendIQ2020Command(0x29, 0x01, 0x40, cmd, sizeof(cmd));
		break;
	case BUTTON_RESET_CARTRIDGE:
		cmd[8] = 0x02;  // 02 01 02 FF
		cmd[10] = 0x02;
		cmd[11] = 0xFF;
		sendIQ2020Command(0x29, 0x01, 0x40, cmd, sizeof(cmd));
		break;
	case BUTTON_CONFIRM_MANUAL_TEST:
		cmd[8] = 0x01; // 01 01 FF FF
		sendIQ2020Command(0x29, 0x01, 0x40, cmd, sizeof(cmd));
		break;
	case BUTTON_REBOOT_CONTROLLER: {
		// System reset (0273), see "IQ2020 Reboot Command" in documentation/protocol.md: 01 1F 40 0273 3487E5
		unsigned char rebootCmd[] = { 0x02, 0x73, 0x34, 0x87, 0xE5 };
		sendIQ2020Command(0x01, 0x1F, 0x40, rebootCmd, sizeof(rebootCmd));
		break;
	}
	default:
		return;
	}
	next_poll = ::millis() + 100;
}
#endif

// Pass set point, water temperature and heater state on to the climate entity, in the unit of the board (direct mode)
void IQ2020Component::directClimate() {
	if (g_iq2020_climate == NULL) return;
	if (temp_celsius) { g_iq2020_climate->updateTempsC(target_temp, current_temp, climateActionCode()); }
	else { g_iq2020_climate->updateTempsF(target_temp, current_temp, climateActionCode()); }
}

// New reading of set point and water temperature (direct mode). Also walks towards a requested set point:
// one step of 0.5 degree Celsius or 1 degree Fahrenheit, then wait until the board itself reports the new value.
void IQ2020Component::directTemps(float target, float current) {
	bool changed = (target != target_temp) || (current != current_temp);
#ifdef USE_SENSOR
	esphome::sensor::Sensor *target_sensor = temp_celsius ? this->target_c_temp_sensor_ : this->target_f_temp_sensor_;
	esphome::sensor::Sensor *current_sensor = temp_celsius ? this->current_c_temp_sensor_ : this->current_f_temp_sensor_;
	if ((target != target_temp) && (target_sensor != nullptr)) { target_sensor->publish_state(target); }
	if ((current != current_temp) && (current_sensor != nullptr)) { current_sensor->publish_state(current); }
#endif
	target_temp = target;
	current_temp = current;
	if (changed) { directClimate(); }
	if (direct_goal == NOT_SET) return;
	if (std::fabs(direct_goal - target) < 0.25f) { direct_goal = NOT_SET; return; }
	if (target == direct_from) {
		if (++direct_same < 5) return; // The board can report the old value for a moment
		if (++direct_fail >= 3) { ESP_LOGW(TAG, "Set point does not move, stopped at %.1f", target); direct_goal = NOT_SET; return; }
	}
	direct_from = target;
	direct_same = 0;
	directQueue(0x01, 0x1F, 0x01, 0x09, 0xFF, (direct_goal > target) ? 0x01 : 0xFF);
	direct_goal_time = ::millis();
}

void IQ2020Component::setTempAction(float newtemp) {
	if (status_reads_) {
		if (target_temp == NOT_SET) { ESP_LOGW(TAG, "Set point still unknown, request ignored"); return; }
		// One step is 0.5 degree Celsius or 1 degree Fahrenheit, the limits are those of the board
		float goal = temp_celsius ? (std::round(newtemp * 2) / 2) : std::round(esphome::celsius_to_fahrenheit(newtemp));
		float lowest = temp_celsius ? 26.5f : 80.0f, highest = temp_celsius ? 40.0f : 104.0f;
		if (goal < lowest) goal = lowest;
		if (goal > highest) goal = highest;
		direct_goal = goal;
		direct_from = NOT_SET;
		direct_same = 0;
		direct_fail = 0;
		direct_goal_time = ::millis() - 1000;
		return;
	}
	//ESP_LOGD(TAG, "setTempAction: new=%f", newtemp);

	if (temp_celsius) {
		pending_temp = (std::round(newtemp * 2) / 2); // Round to the nearest .5
	}
	else {
		pending_temp = std::round(esphome::celsius_to_fahrenheit(newtemp)); // Convert and round to the nearest integer
	}
	pending_temp_retry = 2;

	if (pending_temp_cmd == NOT_SET) { // If there are no outstanding temp commands in-flight, send one now.
		unsigned char deltaSteps = ((temp_celsius ? 2 : 1) * (pending_temp - target_temp));
		ESP_LOGD(TAG, "setTempAction: new=%f, target=%f, deltasteps=%d", pending_temp, target_temp, deltaSteps);
		if (deltaSteps == 0) { pending_temp = NOT_SET; return; }
		pending_temp_cmd = pending_temp;
		unsigned char changeTempCmd[] = { 0x01, 0x09, 0xFF, deltaSteps };
		sendIQ2020Command(0x01, 0x1F, 0x40, changeTempCmd, 4); // Adjust temp
	}
}

// Update the state of a switch or jet from the hot tub.
// If you set state to NOT_SET, that indicates that whatever state we wanted to go to, we got a confirmation.
void IQ2020Component::setSwitchState(unsigned int switchid, int state) {
	ESP_LOGD(TAG, "setSwitchState, switchid = %d, status = %d", switchid, state);
	if (state == NOT_SET) {
		if (switch_pending[switchid] == NOT_SET) return;
		state = switch_pending[switchid];
		switch_pending[switchid] = NOT_SET;
	}
	if (state != switch_state[switchid]) {
		switch_state[switchid] = state;
		switch_pending[switchid] = NOT_SET;
		if (g_iq2020_switch[switchid] != NULL) { g_iq2020_switch[switchid]->publish_state(state != 0); }
		if ((switchid >= SWITCH_JETS1) && (switchid <= SWITCH_JETS3) && (g_iq2020_fan[switchid - SWITCH_JETS1] != NULL)) { g_iq2020_fan[switchid - SWITCH_JETS1]->updateState(state); }
		if ((switchid == SWITCH_BLOWER) && (g_iq2020_fan[FAN_BLOWER] != NULL)) { g_iq2020_fan[FAN_BLOWER]->updateState(state); }
	}
}

// Update the state of a selector
// If you set state to NOT_SET, that indicates that whatever state we wanted to go to, we got a confirmation.
#ifdef USE_IQ2020_SELECT
void IQ2020Component::setSelectState(unsigned int selectid, int state) {
	ESP_LOGD(TAG, "setSelectState, selectid = %d, status = %d", selectid, state);
	if (state == NOT_SET) {
		if (select_pending[selectid] == NOT_SET) return;
		state = select_pending[selectid];
		select_pending[selectid] = NOT_SET;
	}
	if (state != select_state[selectid]) {
		select_state[selectid] = state;
		select_pending[selectid] = NOT_SET;
		if (g_iq2020_select[selectid] != NULL) { g_iq2020_select[selectid]->publish_state_ex(state); }
	}
}
#endif

// Update the state of a number
// If you set state to NOT_SET, that indicates that whatever state we wanted to go to, we got a confirmation.
#ifdef USE_IQ2020_NUMBER
void IQ2020Component::setNumberState(unsigned int numberid, int value) {
	ESP_LOGD(TAG, "setNumberState, numberid = %d, value = %d", numberid, value);
	if (value == NOT_SET) {
		if (number_pending[numberid] == NOT_SET) return;
		value = number_pending[numberid];
		number_pending[numberid] = NOT_SET;
	}
	if (value != number_state[numberid]) {
		number_state[numberid] = value;
		number_pending[numberid] = NOT_SET;
		if (g_iq2020_number[numberid] != NULL) { g_iq2020_number[numberid]->publish_state(value); }
	}
}
#endif

// Compute the current climate action code by combining the induction heater state (temp_action)
// with the coolzone compressor state, when coolzone is enabled.
int IQ2020Component::climateActionCode() {
	bool induction = (temp_action != NOT_SET) && (temp_action != 0);
	if (coolzone_enabled_) {
		if (coolzone_state == COOLZONE_STATE_COOLING) { return CLIMATE_ACT_COOLING; }
		if (induction || (coolzone_state == COOLZONE_STATE_HEATING)) { return CLIMATE_ACT_HEATING; }
		if (coolzone_state == COOLZONE_STATE_STANDBY) { return CLIMATE_ACT_IDLE; }
		if (coolzone_state == COOLZONE_STATE_OFF) { return CLIMATE_ACT_OFF; }
	}
	return induction ? CLIMATE_ACT_HEATING : CLIMATE_ACT_OFF;
}

// Set the coolzone heat pump mode (0x00 to 0x04) by sending command 0x1D07.
void IQ2020Component::setCoolzoneMode(int mode) {
	if ((mode < 0) || (mode > 0x04)) { return; }
	ESP_LOGD(TAG, "setCoolzoneMode, mode = %d", mode);
	unsigned char cmd[] = { 0x1D, 0x07, (unsigned char)mode, 0x00 };
	sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Set coolzone mode
	next_poll = ::millis() + 100; // Poll soon to confirm the new state
}

void IQ2020Component::pollState() {
	if (!active_) return;

	// If we don't have the version string, fetch it now.
	if (versionstr.empty() && !version_polling_done) {
#ifdef USE_TEXT_SENSOR
		if (this->version_sensor_ == nullptr) {
			// Version sensor not configured, don't bother polling for the version.
			version_polling_done = true;
		}
		else if (version_poll_count >= 10) {
			// Give up after 10 tries and continue with an empty version string.
			ESP_LOGE(TAG, "Failed to get version after %d tries, continuing without it", version_poll_count);
			version_polling_done = true;
		}
		else {
			ESP_LOGD(TAG, "Poll Version");
			version_poll_count++;
			unsigned char cmd[] = { 0x01, 0x00 };
			sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Get version string
			return;
		}
#else
		// Text sensors aren't compiled in, so the version can't be configured; skip polling for it.
		version_polling_done = true;
#endif
	}

#ifdef USE_IQ2020_SELECT
	// If we don't have the audio status, fetch it now.
	if ((got_audio_data < 3) && (select_state[SELECT_AUDIO_SOURCE] == NOT_SET || switch_state[SWITCH_AUDIO_POWER] == NOT_SET)) {
		ESP_LOGD(TAG, "Poll Audio");
		got_audio_data++;
		unsigned char cmd[] = { 0x19, 0x01 };
		sendIQ2020Command(0x01, 0x1F, 0x40, cmd, sizeof(cmd)); // Get audio status
		if (status_reads_) { next_poll = ::millis() + 1000; } // Older boards refuse this, so do not wait long before the first values
		return;
	}
#endif

#ifdef USE_SENSOR
	if ((got_iq_data < 5) &&
		(this->iq_va_sensor_ || this->iq_vb_sensor_ || this->iq_vc_sensor_ || this->iq_orp_sensor_ ||
		 this->iq_chlorine_sensor_ || this->iq_ph_sensor_ || this->iq_hoursleft_sensor_) &&
		((got_iq_data < 3) || ((::millis() - last_iq_poll) >= (this->polling_rate_ * 1000UL)))) {
		if (got_iq_data == 3) { ESP_LOGW(TAG, "Freshwater IQ not responding, retrying"); }
		ESP_LOGD(TAG, "Poll Freshwater IQ");
		if (got_iq_data < 3) { got_iq_data++; }
		last_iq_poll = ::millis();
		// Get Freshwater IQ status. No command can be sent after this one since this module will
		// respond right away even of more data is being sent.
		unsigned char cmd[] = { 0x23, 0xD1, 0x00 };
		sendIQ2020Command(0x37, 0x1F, 0x40, cmd, sizeof(cmd));
		return;
	}
#endif

	if (module_lights_ || status_reads_) { directPoll(); }
	if (status_reads_) {
		// This board rejects the general status poll, the argument-less reads above replace it.
		next_poll = ::millis() + 1000;
		return;
	}

	if (legacy_polling_) {
		ESP_LOGD(TAG, "LegacyPoll");
		unsigned char generalPollCmd[] = { 0x02, 0x55 };
		sendIQ2020Command(0x01, 0x1F, 0x40, generalPollCmd, 2); // Legacy poll general state
	}
	else {
		ESP_LOGD(TAG, "Poll");
		unsigned char generalPollCmd[] = { 0x02, 0x56 };
		sendIQ2020Command(0x01, 0x1F, 0x40, generalPollCmd, 2); // Poll general state
	}
}

// ---- Direct mode (older boards) ----

void IQ2020Component::directQueue(unsigned char dst, unsigned char src, unsigned char b0, unsigned char b1, int b2, int b3) {
	if (dtxq_count >= 24) { ESP_LOGW(TAG, "Direct queue full, command dropped"); return; }
	DirectTxItem* item = &dtxq[(dtxq_head + dtxq_count) % 24];
	item->dst = dst;
	item->src = src;
	item->data[0] = b0;
	item->data[1] = b1;
	item->len = 2;
	if (b2 >= 0) { item->data[2] = (unsigned char)b2; item->len = 3; }
	if ((b2 >= 0) && (b3 >= 0)) { item->data[3] = (unsigned char)b3; item->len = 4; }
	dtxq_count++;
}

void IQ2020Component::directProcessQueue() {
	if ((direct_goal != NOT_SET) && (dtxq_count == 0) && ((::millis() - direct_goal_time) >= 600)) {
		direct_goal_time = ::millis();
		directQueue(0x01, 0x1F, 0x0B, 0x2F); // Check the set point while it is being changed
	}
	if (dtxq_count == 0) return;
	unsigned long now = ::millis();
	if ((long)(now - dtxq_next) < 0) return;          // Leave room for the reply to the previous request
	if ((now - last_rx_time) < 40) return;            // Bus is busy, wait for it to go quiet
	DirectTxItem* item = &dtxq[dtxq_head];
	sendIQ2020Command(item->dst, item->src, 0x40, item->data, item->len);
	dtxq_head = (dtxq_head + 1) % 24;
	dtxq_count--;
	dtxq_next = ::millis() + 150;
}

void IQ2020Component::directPoll() {
	if (dtxq_count > 0) return; // Still busy with the previous round
	// Every second: one read with jets, clean cycle, locks, summer timer and heater. Everything else every fifth round.
	bool full = ((direct_round++ % 5) == 0);
	if (status_reads_) {
		directQueue(0x01, 0x1F, 0x01, 0x01); // Status
		if (full) {
			directQueue(0x01, 0x1F, 0x01, 0x05); // Ready light
			directQueue(0x01, 0x1F, 0x0B, 0x2F); // Set point and water temperature
			directQueue(0x01, 0x1F, 0x0B, 0x11); // Heater outlet temperature
			// Speed of the pumps and the blower that have a fan: 0 = off, 1 = medium, 2 = full
			static const unsigned char speeds[FANCOUNT] = { 0x02, 0x03, 0x04, 0x07 };
			for (int i = 0; i < FANCOUNT; i++) { if (g_iq2020_fan[i] != NULL) { directQueue(0x01, 0x1F, 0x0B, speeds[i]); } }
#ifdef USE_SENSOR
			if ((direct_counter < 10) || ((direct_round % 60) == 1)) {
				// Counters that have a sensor: one per round right after the start, then one per minute
				static const unsigned char counters[10] = { 0x18, 0x19, 0x1A, 0x2A, 0x1B, 0x21, 0x22, 0x24, 0x2B, 0x2C };
				do {
					unsigned char reg = counters[direct_counter++ % 10];
					if (directCounterSensor(reg) != nullptr) { directQueue(0x01, 0x1F, 0x0B, reg); break; }
				} while ((direct_counter % 10) != 0); // At the end of the list, the next turn starts at the top again
			}
#endif
		}
	}
	if (module_lights_ && (full || !status_reads_)) {
		directQueue(0x20, 0x01, 0x17, 0x01, 0x04, 0x00); // Read intensity of all zones
		directQueue(0x20, 0x01, 0x17, 0x05, 0x04, 0x00); // Read color of all zones
		bool speed = false;
#ifdef USE_SENSOR
		speed = (this->lights_main_loop_speed_sensor_ != nullptr);
#endif
#ifdef USE_IQ2020_SELECT
		speed = speed || (g_iq2020_select[SELECT_LIGHTS_CYCLE_SPEED] != NULL);
#endif
		if (speed) { directQueue(0x20, 0x01, 0x17, 0x03, 0x04, 0x00); } // Read cycle speed of all zones
	}
}

#ifdef USE_SENSOR
// Sensor for a counter register, in the same order as the counters in the 0256 status of newer boards. Runtimes are in
// seconds. Heater, jets 1, lifetime and circulation pump were checked against a metering plug. The others are not tested,
// they stay at the same value on the tub that was used.
esphome::sensor::Sensor *IQ2020Component::directCounterSensor(unsigned char reg) {
	switch (reg) {
	case 0x18: return this->heater_total_runtime_sensor_;
	case 0x19: return this->jets1_total_runtime_sensor_;
	case 0x1A: return this->lifetime_runtime_sensor_;
	case 0x1B: return this->power_on_counter_sensor_;
	case 0x21: return this->jets2_total_runtime_sensor_;
	case 0x22: return this->jets3_total_runtime_sensor_;
	case 0x24: return this->lights_total_runtime_sensor_;
	case 0x2A: return this->circ_pump_total_runtime_sensor_;
	case 0x2B: return this->jet1_low_total_runtime_sensor_;
	case 0x2C: return this->jet2_low_total_runtime_sensor_;
	}
	return nullptr;
}
#endif

void IQ2020Component::directStepIntensity(int zone) {
	int target = dl_int_target[zone];
	if (target < 0) return;
	if (dtxq_count > 0) return; // Decide only on a fresh reply, otherwise an older read causes one step too many
	if ((dl_int[zone] == target) || (dl_int_steps[zone] <= 0)) {
#ifdef USE_IQ2020_NUMBER
		if (dl_int[zone] != target) { number_state[NUMBER_LIGHTS1_INTENSITY + zone] = NOT_SET; } // Gave up, show the real level again
#endif
		dl_int_target[zone] = -1;
		return;
	}
	dl_int_steps[zone]--;
	unsigned char action = (target == 0) ? 0x12 : ((dl_int[zone] < target) ? 0x03 : 0x02); // Off, more, less
	directQueue(0x20, 0x01, 0x17, 0x01, zone, action);
}

void IQ2020Component::directStepColor(int zone) {
	int target = dl_col_target[zone];
	if (target < 0) return;
	if (dtxq_count > 0) return; // Same as for the intensity
	if ((dl_col[zone] == target) || (dl_col_steps[zone] <= 0)) {
#ifdef USE_IQ2020_SELECT
		if (dl_col[zone] != target) { select_state[SELECT_LIGHTS1_COLOR + zone] = NOT_SET; } // Gave up, show the real color again
#endif
		dl_col_target[zone] = -1;
		return;
	}
	dl_col_steps[zone]--;
	int ahead = (target - dl_col[zone] + 9) % 9; // A ring of 9: 0 = cycle off, 1 to 7 = colors, 8 = cycle
	directQueue(0x20, 0x01, 0x17, 0x05, zone, (ahead <= 4) ? 0x05 : 0x04); // Next or previous color, whichever is closer
}

// One step towards the requested cycle speed: 0 = off, 1 = slow, 2 = normal, 3 = fast. Applies to all zones with a
// running cycle. "Slower" at speed 1 stops the cycle, "faster" on a zone without a cycle starts it at normal speed.
void IQ2020Component::directStepSpeed() {
#ifdef USE_IQ2020_SELECT
	if (dl_spd_target < 0) return;
	if (dtxq_count > 0) return; // Decide only on a fresh reply
	int zone = -1;
	bool running = false;
	for (int i = 3; i >= 0; i--) {
		if (dl_spd[i] <= 0) continue;
		running = true;
		if (dl_spd[i] != dl_spd_target) { zone = i; }
	}
	if (!running && (dl_spd_target > 0)) {
		// No cycle running: start it on the first zone that has a color select
		for (int i = 3; i >= 0; i--) { if (g_iq2020_select[SELECT_LIGHTS1_COLOR + i] != NULL) { zone = i; } }
	}
	if ((zone < 0) || (dl_spd_steps <= 0)) {
		if (zone >= 0) { select_state[SELECT_LIGHTS_CYCLE_SPEED] = NOT_SET; } // Gave up, show the real speed again
		dl_spd_target = -1;
		return;
	}
	dl_spd_steps--;
	directQueue(0x20, 0x01, 0x17, 0x03, zone, (dl_spd[zone] < dl_spd_target) ? 0x07 : 0x06); // Faster or slower
#endif
}

void IQ2020Component::directLightsReply(int reg, unsigned char* vals) {
	if (reg == 0x01) {
		// Intensity of the 4 zones, 0 to 5
		int any = 0;
		for (int i = 0; i < 4; i++) { dl_int[i] = vals[i]; if (vals[i] != 0) any = 1; }
		switch_pending[SWITCH_LIGHTS] = NOT_SET;
		setSwitchState(SWITCH_LIGHTS, any);
#ifdef USE_SENSOR
		if (this->lights_intensity_underwater_sensor_) this->lights_intensity_underwater_sensor_->publish_state((float)vals[0]);
		if (this->lights_intensity_bartop_sensor_) this->lights_intensity_bartop_sensor_->publish_state((float)vals[1]);
		if (this->lights_intensity_pillow_sensor_) this->lights_intensity_pillow_sensor_->publish_state((float)vals[2]);
		if (this->lights_intensity_exterior_sensor_) this->lights_intensity_exterior_sensor_->publish_state((float)vals[3]);
#endif
		for (int i = 0; i < 4; i++) {
			if (dl_int_target[i] >= 0) { directStepIntensity(i); }
#ifdef USE_IQ2020_NUMBER
			if (dl_int_target[i] < 0) { number_pending[NUMBER_LIGHTS1_INTENSITY + i] = NOT_SET; setNumberState(NUMBER_LIGHTS1_INTENSITY + i, dl_int[i]); }
#endif
		}
	}
	else if (reg == 0x03) {
		// Cycle speed of the 4 zones: 0 = no cycle running, 1 = slow, 2 = normal, 3 = fast
		for (int i = 0; i < 4; i++) { dl_spd[i] = vals[i]; }
#ifdef USE_SENSOR
		if (this->lights_main_loop_speed_sensor_) this->lights_main_loop_speed_sensor_->publish_state((float)vals[0]);
#endif
		if (dl_spd_target >= 0) { directStepSpeed(); }
#ifdef USE_IQ2020_SELECT
		if (dl_spd_target < 0) {
			int speed = 0; // Of the first zone with a running cycle
			for (int i = 3; i >= 0; i--) { if (dl_spd[i] > 0) { speed = dl_spd[i]; } }
			select_pending[SELECT_LIGHTS_CYCLE_SPEED] = NOT_SET;
			setSelectState(SELECT_LIGHTS_CYCLE_SPEED, speed);
		}
#endif
	}
	else if (reg == 0x05) {
		// Color of the 4 zones: 0 = cycle off, 1 to 7 = colors, 8 = cycle
		for (int i = 0; i < 4; i++) { dl_col[i] = vals[i]; }
#ifdef USE_SENSOR
		if (this->lights_color_underwater_sensor_) this->lights_color_underwater_sensor_->publish_state((float)vals[0]);
		if (this->lights_color_bartop_sensor_) this->lights_color_bartop_sensor_->publish_state((float)vals[1]);
		if (this->lights_color_pillow_sensor_) this->lights_color_pillow_sensor_->publish_state((float)vals[2]);
		if (this->lights_color_exterior_sensor_) this->lights_color_exterior_sensor_->publish_state((float)vals[3]);
#endif
		for (int i = 0; i < 4; i++) {
			if (dl_col_target[i] >= 0) { directStepColor(i); }
#ifdef USE_IQ2020_SELECT
			if (dl_col_target[i] < 0) {
				select_pending[SELECT_LIGHTS1_COLOR + i] = NOT_SET;
				setSelectState(SELECT_LIGHTS1_COLOR + i, (dl_col[i] == 0) ? 9 : dl_col[i]);
			}
#endif
		}
	}
}

IQ2020Component::Client::Client(std::unique_ptr<esphome::socket::Socket> socket, std::string identifier, size_t position)
	: socket(std::move(socket)), identifier{ identifier }, position{ position } {
}
