/*
 * This file is part of EasyRPG Player.
 *
 * EasyRPG Player is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * EasyRPG Player is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with EasyRPG Player. If not, see <http://www.gnu.org/licenses/>.
 */

#include "game_destiny.h"
#include "baseui.h"
#include "filefinder.h"
#include "directory_tree.h"
#include "output.h"
#include "player.h"
#include "main_data.h"
#include "game_actors.h"
#include "game_variables.h"
#include "game_switches.h"
#include "game_map.h"
#include "game_event.h"
#include "game_player.h"
#include "game_pictures.h"
#include "game_runtime_patches.h"
#include "game_screen.h"
#include "game_system.h"
#include "game_interpreter.h"
#include "game_party.h"
#include "scene.h"
#include "scene_save.h"
#include "scene_map.h"
#include "cache.h"
#include "bitmap.h"
#include "sprite_picture.h"
#include "spriteset_map.h"
#include "input.h"
#include "rand.h"
#include "utils.h"
#include "image_bmp.h"
#include "pending_message.h"
#include "game_message.h"

#include <png.h>
#include <zlib.h>
#include <lcf/reader_util.h>
#include <fmt/format.h>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <chrono>
#include <optional>

#ifndef EMSCRIPTEN
#	include "exe_reader.h"
#	if defined(_WIN32) || defined(_WIN64)
#		ifndef NOMINMAX
#			define NOMINMAX
#		endif
#		ifndef WIN32_LEAN_AND_MEAN
#			define WIN32_LEAN_AND_MEAN
#		endif
#		include <winsock2.h>
#		include <ws2tcpip.h>
#		pragma comment(lib, "ws2_32.lib")
#	else
#		include <sys/socket.h>
#		include <sys/select.h>
#		include <netinet/in.h>
#		include <arpa/inet.h>
#		include <netdb.h>
#		include <unistd.h>
#		include <fcntl.h>
#		include <errno.h>
#	endif
#endif

using lcf::ToString;
using lcf::rpg::EventCommand;
using lcf::rpg::SaveEventExecFrame;

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Internal Helpers, Error Table & Networking Primitives
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace {
	constexpr double kPi = 3.14159265358979323846;
	constexpr double kE  = 2.71828182845904523536;

	constexpr std::array<Destiny::ErrorItem, Destiny::MAX_ERROR_COUNT> kDestinyErrorItems = {{
		{ "Unbekannter Fehler", "Unknown error",
		  "Es ist ein unbekannter Fehler aufgetreten!", "An unknown error has occured!" },
		{ "Fehler 1: Syntax", "Error 1: Syntax",
		  "Die Syntax ist ungültig!", "The syntax is invalid!" },
		{ "Fehler 2: Kein Wert angegeben", "Error 2: No value specified",
		  "Es wird ein Wert erwartet, jedoch wurde keiner angegeben!", "A value is expected, but no one has been specified!" },
		{ "Fehler 3: Unbekannter Bezeichner", "Error 3: Unknown identifier",
		  "Es wurde ein unbekannter Name angegeben!", "An unknown identifier has been specified!" },
		{ "Fehler 4: Konvertierungsfehler", "Error 4: Conversion error",
		  "Es ist ein Fehler bei der Konvertierung von zwei Datentypen aufgetreten!", "An error occured during the conversion of two data types!" },
		{ "Fehler 5: Schreibzugriff auf Nur-Lese-Wert", "Error 5: Write access on a read-only value",
		  "Es wurde versucht einen Nur-Lese-Wert zu schreiben!", "It was tried to write a read-only value!" },
		{ "Fehler 6: Überschreitung der Arraygrenzen", "Error 6: Overrun of the array bounds",
		  "Es wurde versucht auf einen Wert außerhalb der Arraygrenzen zuzugreifen!", "It was tried to access a value outside the array boundaries!" },
		{ "Fehler 7: Wert außerhalb des zulässigen Wertebereichs", "Error 7: Value outside of the valid value range",
		  "Es wurde versucht einen Wert zu konvertieren, welcher außerhalb des zulässigen Wertebereichs für den angegebenen Datentyp liegt!", "It was tried to convert a value, which is outside of the valid value range for the specified data type!" },
		{ "Fehler 8: Fehler bei der Speicherverwaltung", "Error 8: Error at the memory management",
		  "Beim Verwalten des Speichers ist ein Fehler aufgetreten!\r\nMöglicherweise steht kein weiterer freier Speicher mehr zu Verfügung.\r\nEin Neustart des Spiels oder des Computers könnte das Problem beheben.", "An error occured during the management of the memory!\r\nMaybe there is no more free memory available, anymore.\r\nA restart of the game or the computer could solve this problem." },
		{ "Fehler 9: Unzulässiger Wert", "Error 9: Invalid value",
		  "Es wurde ein unzulässiger Wert für einen Parameter oder eine Schreibaktion angegeben.", "An invalid value has been specified for a parameter or a write action." },
		{ "Fehler 10: Binäre Operation mit Gleitkommawert", "Error 10: Binary operation with floating point value",
		  "Es wurde versucht eine binäre Operation mit einem Gleitkommawert auszuführen!", "It was tried to execute a binary operation with a floating point value!" },
		{ "Fehler 11: Mathematische Operation mit Switch", "Error 11: Mathematical operation with switch",
		  "Es wurde versucht eine mathematische Operation mit einem Switch auszuführen!", "It was tried to execute a mathematical operation with a switch!" },
		{ "Fehler 12: Mathematische Operation mit String", "Error 12: Mathematical operation with string",
		  "Es wurde versucht eine mathematische Operation mit einem String auszuführen!", "It was tried to execute a mathematical operation with a string!" },
		{ "Fehler 13: Gleitkommafehler", "Error 13: Floating point error",
		  "Es ist ein Fehler bei der Berechnung eines Gleitkommawertes aufgetreten!", "An error occured during the calculation of a floating point value!" },
		{ "Fehler 14: Zu lange Dezimalzahl", "Error 14: Too long decimal number",
		  "Es wurde versucht eine Dezimalzahl zu laden, welche zu viele Ziffern enthält!", "It was tried to load a decimal number, which contains too much digits!" },
		{ "Fehler 15: Division durch Null", "Error 15: Division by zero",
		  "Es wurde versucht eine Division durch Null durchzuführen!", "It was tried to divide by zero!" },
		{ "Fehler 16: Ungültiges Stringformat", "Error 16: Invalid string format",
		  "Der String befindet sich in einem ungültigen Format, weshalb er nicht in einen anderen Datentyp konvertiert werden kann!", "The string is in an invalid format, so it can't be converted into an other data type!" },
		{ "Fehler 17: Ungültige Textposition", "Error 17: Invalid text position",
		  "Die angegebene Textposition liegt außerhalb des gültigen Stringbereichs.", "The specified text position is outside of the string boundaries." },
		{ "Fehler 18: Bild nicht initialisiert", "Error 18: Picture not initialized",
		  "Es wurde versucht auf eine Bildeigenschaft (AuroraSheet) zuzugreifen, welche nur dann verfügbar ist, wenn bereits ein Bild geladen/erstellt/kopiert wurde.", "It was tried to access a picture (AuroraSheet) property, which is only available if the picture has been already loaded/created/copied." },
		{ "Fehler 19: Pixel außerhalb des Bildbereichs", "Error 19: Pixel outside of the picture's area",
		  "Es wurde versucht auf einen Bereich außerhalb des Bildes (AuroraSheet) zuzugreifen!", "It was tried to access an area outside of the picture (AuroraSheet) boundaries!" },
		{ "Fehler 20: Selbes Quell- und Zielbild mit Überlappung", "Error 20: Same source and destination picture with overlapping",
		  "Es wurde versucht einen Bildbereich in einen anderen Bereich des selben Bildes zu kopieren, wobei sich die Bereiche überlappen!", "It was tried to copy an area to another area inside of the same picture with overlapping areas!" },
		{ "Fehler 21: Eintrag außerhalb der 256-Farbenpalette", "Error 21: Entry outside of the 256 color palette",
		  "Bei einer 256-Farbenpalette sind nur Eintr\xE4ge von 0-255 g\xFCltig!", "At a 256 color palette are only entries from 0 to 255 valid!" },
		{ "Fehler 22: Socket Startup fehlgeschlagen", "Error 22: Socket startup failed",
		  "Es können auf diesem Computer keine Sockets erstellt werden! Entweder verfügt dieser Computer nicht über die nötige Hardware oder er muss neugestartet werden.", "It is not possible to create sockets on this computer! Either this computer doesn't have the required hardware or it must be rebooted." },
		{ "Fehler 23: Kein freies Socket vorhanden", "Error 23: No free socket available",
		  "Es sind keine weiteren freien Sockets zum Annehmen der eingehenden Verbindung verfügbar!", "There are no more free sockets available to accept the incoming connection!" },
		{ "Fehler 24: Socket konnte nicht erstellt werden", "Error 24: Socket couldn't be created",
		  "Mit den angegebenen Parametern konnte kein Socket erstellt werden!", "The socket couldn't be created with the specified parameters!" },
		{ "Fehler 25: Socket nicht geschlossen", "Error 25: Socket not closed",
		  "Es wurde versucht eine Operation auszuführen, wofür ein geschlossenes Socket benötigt wird!", "It was tried to execute an operation, which requires a closed socket!" },
		{ "Fehler 26: Socket nicht geöffnet", "Error 26: Socket not open",
		  "Es wurde versucht eine Operation auszuführen, wofür ein geöffnetes Socket benötigt wird!", "It was tried to execute an operation, which requires an open socket!" },
		{ "Fehler 27: Verbindung fehlgeschlagen", "Error 27: Connection failed",
		  "Zu der angegebenen Adresse konnte keine Verbindung hergestellt werden!", "It was not possible to connect to the specified address!" },
		{ "Fehler 28: Ungültige Operation für diesen Sockettyp", "Error 28: Invalid operation for this socket type",
		  "Es wurde versucht eine Operation auszuführen, welche einen anderen Sockettyp benötigt!", "It was tried to execute an operation, which requires an other socket type!" },
		{ "Fehler 29: Fehler bei Socketoperation", "Error 29: Error at socket operation",
		  "Bei dem Versuch auf das Socket zuzugreifen ist ein Fehler aufgetreten!", "An error occured during the attemption to access the socket!" },
		{ "Fehler 30: Out-of-Band", "Error 30: Out of band",
		  "Es sind ungültige Daten (OOB) beim Socket angekommen!", "Invalid data (OOB) has been received!" },
		{ "Fehler 31: String zu lang", "Error 31: String too long",
		  "Strings dürfen nur mit einer maximalen Länge von 255 Zeichen versandt werden!", "Strings may not exceed the total length of 255 for a transmission!" },
		{ "Fehler 32: Das Dateihandle ist nicht frei", "Error 32: The file handle is not free",
		  "Mit dem angegebenen Dateihandle ist noch eine Datei geöffnet!", "A file is still being open with the specified file handle!" },
		{ "Fehler 33: Der Pfad konnte nicht aufgelöst werden", "Error 33: Can't resolve path",
		  "Es war nicht möglich den angegebenen Pfad aufzulösen!", "It was not possible to resolve the specified path!" },
		{ "Fehler 34: Keine Zugriffsberechtigung", "Error 34: No permission",
		  "Es wurde versucht auf einen Pfad außerhalb des Spielverzeichnisses zuzugreifen!", "It was tried to access a path outside of the game directory!" },
		{ "Fehler 35: Datei konnte nicht geöffnet werden", "Error 35: Couldn't open file",
		  "Es war nicht möglich die angegebene Datei zu öffnen/erstellen!", "It was not possible to open/create the specified file!" },
		{ "Fehler 36: Datei nicht geöffnet", "Error 36: File not open",
		  "Mit dem angegebenen Handle wurde noch keine Datei geöffnet!", "There is no file opened with the specified handle!" },
		{ "Fehler 37: Kein Dateizugriff möglich", "Error 37: No file access possible",
		  "Beim Zugriff auf die Datei ist ein Fehler aufgetreten!", "An error occured during file access!" },
		{ "Fehler 38: Ordner konnte nicht erstellt werden", "Error 38: Couldn't create folder",
		  "Es war nicht möglich den angegebenen Ordner zu erstellen!", "It was not possible to create the specified folder!" },
		{ "Fehler 39: Ordner konnte nicht gelöscht werden", "Error 39: Couldn't remove folder",
		  "Es war nicht möglich den angegebenen Ordner zu löschen! Möglicherweise ist das Verzeichnis nicht leer?", "It was not possible to remove the specified folder! Maybe the directory isn't empty?" },
		{ "Fehler 40: Datei/Ordner konnte nicht umbenannt werden", "Error 40: Couldn't rename file/folder",
		  "Es war nicht möglich die angegebene Datei/den angegebenen Ordner umzubenennen!", "It was not possible to rename the specified file/folder!" },
		{ "Fehler 41: Datei konnte nicht kopiert werden", "Error 41: Couldn't copy file",
		  "Es war nicht möglich die angegebene Datei zu dem angegebenen Pfad zu kopieren!", "It was not possible to copy the specified file to the specified path!" },
		{ "Fehler 42: Datei konnte nicht gelöscht werden", "Error 42: Couldn't delete file",
		  "Es war nicht möglich die angegebene Datei zu löschen!", "It was not possible to delete the specified file!" },
		{ "Fehler 43: Attribute konnten nicht gelesen werden", "Error 43: Couldn't read attributes",
		  "Es war nicht möglich die Attribute der angegebenen Datei/des angegebenen Ordners auszulesen!", "It was not possible to read the attributes of the specified file/folder!" },
		{ "Fehler 44: Attribute konnten nicht geschrieben werden", "Error 44: Couldn't write attributes",
		  "Es war nicht möglich die Attribute der angegebenen Datei/des angegebenen Ordners zu schreiben!", "It was not possible to write the attributes of the specified file/folder!" },
		{ "Fehler 45: Suche bereits geöffnet", "Error 45: Search still open",
		  "Bevor eine neue Suche gestartet wird, muss zuerst die vorhergehende geschlossen werden!", "You must close the previous search before you can start a new one!" },
		{ "Fehler 46: Suche konnte nicht gestartet werden", "Error 46: Couldn't start search",
		  "Es war nicht möglich mit der angegebenen Suchmaske eine Suche zu starten!", "It was not possible to start a search with the specified search mask!" },
		{ "Fehler 47: Suche nicht gestartet", "Error 47: Search not started",
		  "Es ist noch keine Suche gestartet worden!", "No search has been started, yet!" },
		{ "Fehler 48: Geblockte DestinyFunktion", "Error 48: Blocked Destiny function",
		  "Es wurde versucht eine DestinyFunktion aufzurufen, welche auf diesem Computer geblockt ist!", "It was tried to execute a Destiny function, which is blocked on this computer!" },
		{ "Fehler 49: Dateiausführung nicht möglich", "Error 49: File execution not possible",
		  "Die angegebene Datei konnte nicht ausgeführt werden!", "The specified file couldn't be executed!" },
		{ "Fehler 50: Nicht genügend Parameter", "Error 50: Not enough parameters",
		  "Es wurden nicht genügend Parameter zum Aufruf dieser Methode/Eigenschaft angegeben!", "Not enough parameters have been specified to call this method/property!" },
		{ "Fehler 51: Nicht vergleichbar", "Error 51: Not comparable",
		  "Die angegebenen Werte sind nicht miteinander vergleichbar!", "The specified values are not comparable, together!" },
		{ "Fehler 52: Ungültiges Vor-/Nachzeichen", "Error 52: Invalid pre/post sign",
		  "Das angegebene Vor- bzw. Nachzeichen ist ungültig!", "The specified pre/post sign is invalid!" },
		{ "Fehler 53: Wert darf hier nicht geschrieben werden", "Error 53: Value may not been written here",
		  "An der angegebenen Stelle darf keine Schreibaktion durchgeführt werden!", "No write action may be executed at the specified position!" },
		{ "Fehler 54: EndIf fehlt", "Error 54: Missing EndIf",
		  "Es wird vor der angegebenen Stelle ein EndIf erwartet!", "An EndIf is expected before the current position!" },
		{ "Fehler 55: Loop fehlt", "Error 55: Missing Loop",
		  "Es wird vor der angegebenen Stelle ein Loop erwartet!", "A Loop is expected before the current position!" },
		{ "Fehler 56: Bedingung fehlt", "Error 56: Missing condition",
		  "Es wird eine Bedingung für die Schleife/Verzweigung erwartet!", "A condition is expected for the loop/if!" },
		{ "Fehler 57: Next fehlt", "Error 57: Missing Next",
		  "Es wird vor der angegebenen Stelle ein Next erwartet!", "A Next is expected before the current position!" },
		{ "Fehler 58: Case fehlt", "Error 58: Missing Case",
		  "Es wird vor der angegebenen Stelle ein Case erwartet!", "A Case is expected before the current position!" },
		{ "Fehler 59: EndSwitch fehlt", "Error 59: Missing EndSwitch",
		  "Es wird vor der angegebenen Stelle ein EndSwitch erwartet!", "An EndSwitch is expected before the current position!" },
		{ "Fehler 60: Break ist hier nicht erlaubt", "Error 60: Break is not allowed here",
		  "Break darf nur innerhalb von Schleifen und Switch-Cases verwendet werden!", "Break may only be used inside of loops or switch cases!" },
		{ "Fehler 61: Continue ist hier nicht erlaubt", "Error 61: Continue is not allowed here",
		  "Continue darf nur innerhalb von Schleifen verwendet werden!", "Continue may only be used inside of loops!" },
		{ "Fehler 62: Ungültiges Handle", "Error 62: Invalid handle",
		  "Das angegebene Handle ist ungültig!", "The specified handle is invalid!" },
		{ "Fehler 63: Operator erwartet", "Error 63: Operator expected",
		  "Es wird ein Operator oder ein Semikolon erwartet, aber keines von beidem angegeben.", "An operator or a semicolon is expected, but none of them has been specified." },
		{ "Fehler 64: Zugriff auf Speicherslot nicht möglich", "Error 64: Can't access save slot",
		  "Es ist ein Fehler beim Zugriff auf einen Speicherslot aufgetreten.\r\nMöglicherweise steht nicht genügend Speicherplatz zur Verfügung, das Medium ist schreibgeschützt oder der Speicherslot ist defekt.", "An error occured while trying to access a save slot.\r\nMaybe there is not enough free disk space, the medium is write-protected or the save slot is corrupted." },
		{ "Fehler 65: Exception aufgetreten", "Error 65: Exception occured",
		  "Es ist eine Exception aufgetreten während ein RPG_RT-Befehl ausgeführt wurde.", "An exception occured during execution of a RPG_RT command." },
		{ "Fehler 66: Ungültiges Schleifenoperator-Level", "Error 66: Invalid loop operator level",
		  "Die auf Continue/Break folgende Zahl (1, falls nicht angegeben) stimmt nicht mit der Anzahl offener Schleifen/Switch-Cases überein!", "The following number after break/continue (1 assumed, if missing) doesn't match to the number of open loops/switch cases!" },
		{ "Fehler 67: Continue verweist nicht auf Schleife", "Error 67: Continue doesn't point to loop",
		  "Continue verweist auf ein Switch-Case, welches aber keine Schleife ist!", "Continue does point to a switch case, which isn't a loop!" },
		{ "Fehler 68: Falsche Spielversion", "Error 68: Wrong game version",
		  "Es wurde versucht auf eine Eigenschaft/Methode zuzugreifen, welche für die verwendete Spielversion nicht gültig ist!", "It was tried to access a property/method, which is invalid for the used game version!" }
	}};

	std::string GetDestinyErrorTitle(int code, bool german) {
		int idx = (code >= 0 && code < Destiny::MAX_ERROR_COUNT) ? code : Destiny::ERROR_UNKNOWN;
		const auto& item = kDestinyErrorItems[idx];
		return german ? item.title_de : item.title_en;
	}

#ifndef EMSCRIPTEN
	void EnsureWsaInitialized() {
#	if defined(_WIN32) || defined(_WIN64)
		static bool initialized = false;
		if (!initialized) {
			WSADATA wsa{};
			if (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) {
				initialized = true;
			}
		}
#	endif
	}

	void CloseNativeSocket(int& sock) {
		if (sock >= 0) {
#	if defined(_WIN32) || defined(_WIN64)
			closesocket(static_cast<SOCKET>(sock));
#	else
			close(sock);
#	endif
			sock = -1;
		}
	}

	void SetSocketNonBlocking(int sock, bool non_blocking) {
		if (sock < 0) {
			return;
		}
#	if defined(_WIN32) || defined(_WIN64)
		u_long mode = non_blocking ? 1 : 0;
		ioctlsocket(static_cast<SOCKET>(sock), FIONBIO, &mode);
#	else
		int flags = fcntl(sock, F_GETFL, 0);
		if (flags >= 0) {
			fcntl(sock, F_SETFL, non_blocking ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
		}
#	endif
	}

	bool IsSocketWouldBlock() {
#	if defined(_WIN32) || defined(_WIN64)
		int err = WSAGetLastError();
		return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
#	else
		return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINPROGRESS;
#	endif
	}
#endif

	template <typename T>
	T ReadLE(const uint8_t* ptr) {
		T val{};
		std::memcpy(&val, ptr, sizeof(T));
		if constexpr (sizeof(T) == 2) {
			uint16_t tmp;
			std::memcpy(&tmp, &val, 2);
			Utils::SwapByteOrder(tmp);
			std::memcpy(&val, &tmp, 2);
		} else if constexpr (sizeof(T) == 4) {
			uint32_t tmp;
			std::memcpy(&tmp, &val, 4);
			Utils::SwapByteOrder(tmp);
			std::memcpy(&val, &tmp, 4);
		} else if constexpr (sizeof(T) == 8) {
			double tmp;
			std::memcpy(&tmp, &val, 8);
			Utils::SwapByteOrder(tmp);
			std::memcpy(&val, &tmp, 8);
		}
		return val;
	}

	template <typename T>
	void WriteLE(uint8_t* ptr, T val) {
		if constexpr (sizeof(T) == 2) {
			uint16_t tmp;
			std::memcpy(&tmp, &val, 2);
			Utils::SwapByteOrder(tmp);
			std::memcpy(ptr, &tmp, 2);
		} else if constexpr (sizeof(T) == 4) {
			uint32_t tmp;
			std::memcpy(&tmp, &val, 4);
			Utils::SwapByteOrder(tmp);
			std::memcpy(ptr, &tmp, 4);
		} else if constexpr (sizeof(T) == 8) {
			double tmp;
			std::memcpy(&tmp, &val, 8);
			Utils::SwapByteOrder(tmp);
			std::memcpy(ptr, &tmp, 8);
		} else {
			std::memcpy(ptr, &val, sizeof(T));
		}
	}

	template <typename T>
	void StreamWriteLE(std::ostream& out, T val) {
		uint8_t buf[sizeof(T)];
		WriteLE<T>(buf, val);
		out.write(reinterpret_cast<const char*>(buf), sizeof(T));
	}

	template <typename T>
	bool StreamReadLE(std::istream& in, T& val) {
		uint8_t buf[sizeof(T)];
		in.read(reinterpret_cast<char*>(buf), sizeof(T));
		if (!in.good()) {
			return false;
		}
		val = ReadLE<T>(buf);
		return true;
	}

	bool FlushSocketSendBuffer(Destiny::Socket& s, const Destiny::SocketMeta& meta) {
#ifndef EMSCRIPTEN
		if (s.hSocket < 0) {
			return false;
		}
		size_t sent_total = 0;
		while (sent_total < s.send_buffer.size()) {
			int n = static_cast<int>(send(
				s.hSocket,
				reinterpret_cast<const char*>(s.send_buffer.data() + sent_total),
				static_cast<int>(s.send_buffer.size() - sent_total),
				0
			));
			if (n > 0) {
				sent_total += static_cast<size_t>(n);
			} else if (meta.non_blocking && IsSocketWouldBlock()) {
				break;
			} else {
				return false;
			}
		}
		if (sent_total > 0) {
			s.send_buffer.erase(s.send_buffer.begin(), s.send_buffer.begin() + sent_total);
		}
		return true;
#else
		(void)s;
		(void)meta;
		return false;
#endif
	}

	bool SendAllToSocket(Destiny::Socket& s, const Destiny::SocketMeta& meta, const uint8_t* data, size_t len) {
#ifndef EMSCRIPTEN
		if (s.hSocket < 0) {
			return false;
		}
		s.send_buffer.insert(s.send_buffer.end(), data, data + len);
		return FlushSocketSendBuffer(s, meta);
#else
		(void)s;
		(void)meta;
		(void)data;
		(void)len;
		return false;
#endif
	}

	Game_Character* ResolveCharacterFromHandle(int handle) {
		if (handle < 10000) {
			return nullptr;
		}
		int event_id = handle - 10000;
		if (event_id == Destiny::HERO_HANDLE || event_id == 0) {
			return Main_Data::game_player.get();
		}
		if (event_id == Destiny::BOAT_HANDLE) {
			return Game_Map::GetVehicle(Game_Vehicle::Boat);
		}
		if (event_id == Destiny::SHIP_HANDLE) {
			return Game_Map::GetVehicle(Game_Vehicle::Ship);
		}
		if (event_id == Destiny::AIRSHIP_HANDLE) {
			return Game_Map::GetVehicle(Game_Vehicle::Airship);
		}
		return Game_Map::GetEvent(event_id);
	}

	uint32_t ColorToColorRef(Color c) {
		return static_cast<uint32_t>(c.red)
			| (static_cast<uint32_t>(c.green) << 8)
			| (static_cast<uint32_t>(c.blue) << 16);
	}

	Color ColorRefToColor(uint32_t cref, uint8_t alpha = 255) {
		return Color(
			static_cast<uint8_t>(cref & 0xFF),
			static_cast<uint8_t>((cref >> 8) & 0xFF),
			static_cast<uint8_t>((cref >> 16) & 0xFF),
			alpha
		);
	}

	uint8_t FindOrAddPaletteColor(Destiny::AuroraSheet& sheet, uint32_t cref, int& used_colors) {
		for (int i = 1; i < used_colors; ++i) {
			if (sheet.palette[i] == cref) {
				return static_cast<uint8_t>(i);
			}
		}
		if (used_colors < 256) {
			sheet.palette[used_colors] = cref;
			return static_cast<uint8_t>(used_colors++);
		}
		int best_idx = 1;
		int best_dist = INT_MAX;
		int r1 = cref & 0xFF;
		int g1 = (cref >> 8) & 0xFF;
		int b1 = (cref >> 16) & 0xFF;
		for (int i = 1; i < 256; ++i) {
			int r2 = sheet.palette[i] & 0xFF;
			int g2 = (sheet.palette[i] >> 8) & 0xFF;
			int b2 = (sheet.palette[i] >> 16) & 0xFF;
			int dist = (r1 - r2) * (r1 - r2) + (g1 - g2) * (g1 - g2) + (b1 - b2) * (b1 - b2);
			if (dist < best_dist) {
				best_dist = dist;
				best_idx = i;
			}
		}
		return static_cast<uint8_t>(best_idx);
	}

	void AuroraDrawLine(Destiny::AuroraSheet& sheet, int x1, int y1, int x2, int y2, uint32_t color, int handle) {
		if (sheet.width <= 0 || sheet.height <= 0) {
			return;
		}
		int dx = std::abs(x2 - x1);
		int dy = -std::abs(y2 - y1);
		int sx = x1 < x2 ? 1 : -1;
		int sy = y1 < y2 ? 1 : -1;
		int err = dx + dy;
		int cx = x1;
		int cy = y1;

		BitmapRef next;
		if (!sheet.indexed && sheet.bitmap) {
			next = sheet.CloneBitmapForUpdate();
		}

		uint8_t idx = static_cast<uint8_t>(color & 0xFF);
		Color rgb = ColorRefToColor(color, 255);

		while (true) {
			if (cx >= 0 && cx < sheet.width && cy >= 0 && cy < sheet.height) {
				if (sheet.indexed) {
					sheet.indices[static_cast<size_t>(cy) * sheet.width + cx] = idx;
				} else if (next) {
					if (sheet.transparent && color == 0) {
						next->ClearRect(Rect(cx, cy, 1, 1));
					} else {
						next->FillRect(Rect(cx, cy, 1, 1), rgb);
					}
				}
			}
			if (cx == x2 && cy == y2) {
				break;
			}
			int e2 = 2 * err;
			if (e2 >= dy) { err += dy; cx += sx; }
			if (e2 <= dx) { err += dx; cy += sy; }
		}

		if (sheet.indexed) {
			sheet.dirty = true;
		} else if (next) {
			next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++sheet.version));
			sheet.bitmap = std::move(next);
		}
	}

	bool WildcardMatch(std::string_view pattern, std::string_view text) {
		size_t p = 0, t = 0, star_p = std::string_view::npos, star_t = 0;
		while (t < text.size()) {
			if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
				++p; ++t;
			} else if (p < pattern.size() && pattern[p] == '*') {
				star_p = p++; star_t = t;
			} else if (star_p != std::string_view::npos) {
				p = star_p + 1; t = ++star_t;
			} else {
				return false;
			}
		}
		while (p < pattern.size() && pattern[p] == '*') ++p;
		return p == pattern.size();
	}

	bool LoadIndexedImage(Filesystem_Stream::InputStream& stream, bool transparent, Destiny::AuroraSheet& sheet) {
		if (!stream) return false;
		std::vector<uint8_t> data = Utils::ReadStream(stream);
		if (data.size() < 8) return false;

		if (std::memcmp(data.data(), "XYZ1", 4) == 0) {
			uint16_t w = static_cast<uint16_t>(data[4] | (data[5] << 8));
			uint16_t h = static_cast<uint16_t>(data[6] | (data[7] << 8));
			uLongf dst_size = 768 + static_cast<uLongf>(w) * h;
			std::vector<uint8_t> dst_buf(dst_size);
			if (uncompress(dst_buf.data(), &dst_size, data.data() + 8, static_cast<uLongf>(data.size() - 8)) != Z_OK) {
				return false;
			}
			sheet.Create(w, h, true, transparent, false);
			sheet.has_palette = true;
			for (int i = 0; i < 256; ++i) {
				sheet.palette[i] = static_cast<uint32_t>(dst_buf[i * 3 + 0])
					| (static_cast<uint32_t>(dst_buf[i * 3 + 1]) << 8)
					| (static_cast<uint32_t>(dst_buf[i * 3 + 2]) << 16);
			}
			std::memcpy(sheet.indices.data(), dst_buf.data() + 768, static_cast<size_t>(w) * h);
			return true;
		}

		if (data.size() >= 64 && std::memcmp(data.data(), "BM", 2) == 0) {
			const uint8_t* ptr = data.data() + 10;
			const uint8_t* end = data.data() + data.size();
			uint32_t bits_offset = static_cast<uint32_t>(ptr[0] | (ptr[1] << 8) | (ptr[2] << 16) | (ptr[3] << 24));
			ptr += 4;
			auto hdr = ImageBMP::ParseHeader(ptr, end);
			if (hdr.depth == 8 && hdr.planes == 1 && hdr.compression == 0) {
				bool vflip = hdr.h > 0;
				int h = vflip ? hdr.h : -hdr.h;
				int w = hdr.w;
				const uint8_t* pal = ptr;
				sheet.Create(w, h, true, transparent, false);
				sheet.has_palette = true;
				for (int i = 0; i < hdr.num_colors && i < 256; ++i) {
					const uint8_t* p = pal + i * hdr.palette_size;
					sheet.palette[i] = static_cast<uint32_t>(p[2])
						| (static_cast<uint32_t>(p[1]) << 8)
						| (static_cast<uint32_t>(p[0]) << 16);
				}
				int padding = (-w) & 3;
				const uint8_t* src_pixels = data.data() + bits_offset;
				for (int y = 0; y < h; ++y) {
					const uint8_t* src_row = src_pixels + (vflip ? h - 1 - y : y) * (w + padding);
					if (src_row + w <= end) {
						std::memcpy(sheet.indices.data() + static_cast<size_t>(y) * w, src_row, w);
					}
				}
				return true;
			}
			return false;
		}

		if (data.size() >= 8 && std::memcmp(data.data() + 1, "PNG", 3) == 0) {
			png_structp png_ptr = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
			if (!png_ptr) return false;
			png_infop info_ptr = png_create_info_struct(png_ptr);
			if (!info_ptr) { png_destroy_read_struct(&png_ptr, nullptr, nullptr); return false; }
			if (setjmp(png_jmpbuf(png_ptr))) { png_destroy_read_struct(&png_ptr, &info_ptr, nullptr); return false; }

			struct MemReader { const uint8_t* ptr; size_t rem; } reader{ data.data(), data.size() };
			png_set_read_fn(png_ptr, &reader, [](png_structp p, png_bytep out, png_size_t len) {
				auto* r = static_cast<MemReader*>(png_get_io_ptr(p));
				size_t n = std::min(r->rem, static_cast<size_t>(len));
				std::memcpy(out, r->ptr, n);
				r->ptr += n;
				r->rem -= n;
			});

			png_read_info(png_ptr, info_ptr);
			png_uint_32 w = 0, h = 0;
			int bit_depth = 0, color_type = 0;
			png_get_IHDR(png_ptr, info_ptr, &w, &h, &bit_depth, &color_type, nullptr, nullptr, nullptr);
			if (color_type != PNG_COLOR_TYPE_PALETTE) { png_destroy_read_struct(&png_ptr, &info_ptr, nullptr); return false; }
			png_set_packing(png_ptr);
			png_read_update_info(png_ptr, info_ptr);

			png_colorp pal = nullptr;
			int num_pal = 0;
			if (!png_get_valid(png_ptr, info_ptr, PNG_INFO_PLTE) || !png_get_PLTE(png_ptr, info_ptr, &pal, &num_pal)) {
				png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
				return false;
			}
			sheet.Create(static_cast<int>(w), static_cast<int>(h), true, transparent, false);
			sheet.has_palette = true;
			for (int i = 0; i < num_pal && i < 256; ++i) {
				sheet.palette[i] = static_cast<uint32_t>(pal[i].red)
					| (static_cast<uint32_t>(pal[i].green) << 8)
					| (static_cast<uint32_t>(pal[i].blue) << 16);
			}
			for (png_uint_32 y = 0; y < h; ++y) {
				png_read_row(png_ptr, sheet.indices.data() + static_cast<size_t>(y) * w, nullptr);
			}
			png_read_end(png_ptr, nullptr);
			png_destroy_read_struct(&png_ptr, &info_ptr, nullptr);
			return true;
		}
		return false;
	}

	bool LoadAuroraBinary(Filesystem_Stream::InputStream& stream, Destiny::AuroraSheet& sheet) {
		if (!stream) return false;
		char magic[4] = {};
		stream.read(magic, 4);
		if (!stream.good() || std::memcmp(magic, "AURO", 4) != 0) {
			return false;
		}
		uint32_t w = 0, h = 0;
		uint8_t transp = 1, idx = 1, has_pal = 1;
		if (!StreamReadLE<uint32_t>(stream, w) || !StreamReadLE<uint32_t>(stream, h)) {
			return false;
		}
		stream.read(reinterpret_cast<char*>(&transp), 1);
		stream.read(reinterpret_cast<char*>(&idx), 1);
		stream.read(reinterpret_cast<char*>(&has_pal), 1);
		if (!stream.good() || w == 0 || h == 0 || w > 4096 || h > 4096) {
			return false;
		}
		sheet.Create(static_cast<int>(w), static_cast<int>(h), idx != 0, transp != 0, false);
		sheet.has_palette = (has_pal != 0);
		for (int i = 0; i < 256; ++i) {
			if (!StreamReadLE<uint32_t>(stream, sheet.palette[i])) {
				return false;
			}
		}
		if (sheet.indexed) {
			stream.read(reinterpret_cast<char*>(sheet.indices.data()), static_cast<std::streamsize>(w) * h);
			if (!stream.good()) {
				return false;
			}
		}
		sheet.dirty = true;
		return true;
	}

	bool SaveAuroraBinary(const std::string& norm_path, const Destiny::AuroraSheet& sheet) {
		if (sheet.width <= 0 || sheet.height <= 0 || !sheet.indexed || sheet.indices.empty()) {
			return false;
		}
		auto [dir, filename] = FileFinder::GetPathAndFilename(norm_path);
		if (!dir.empty()) {
			FileFinder::Save().MakeDirectory(dir, true);
		}
		auto out = FileFinder::OpenWrite(norm_path);
		if (!out) {
			return false;
		}

		const uint32_t w = static_cast<uint32_t>(sheet.width);
		const uint32_t h = static_cast<uint32_t>(sheet.height);
		const uint32_t padding = static_cast<uint32_t>((-sheet.width) & 3);
		const uint32_t row_stride = w + padding;
		const uint32_t image_size = row_stride * h;
		const uint32_t bits_offset = 14 + 40 + 256 * 4;
		const uint32_t file_size = bits_offset + image_size;

		// BITMAPFILEHEADER (14 bytes)
		out.write("BM", 2);
		StreamWriteLE<uint32_t>(out, file_size);
		StreamWriteLE<uint32_t>(out, 0);
		StreamWriteLE<uint32_t>(out, bits_offset);

		// BITMAPINFOHEADER (40 bytes)
		StreamWriteLE<uint32_t>(out, 40);
		StreamWriteLE<int32_t>(out, static_cast<int32_t>(w));
		StreamWriteLE<int32_t>(out, static_cast<int32_t>(h)); // Positive = bottom-up
		StreamWriteLE<uint16_t>(out, 1);                      // Planes
		StreamWriteLE<uint16_t>(out, 8);                      // 8-bit indexed
		StreamWriteLE<uint32_t>(out, 0);                      // BI_RGB (uncompressed)
		StreamWriteLE<uint32_t>(out, image_size);
		StreamWriteLE<int32_t>(out, 0);
		StreamWriteLE<int32_t>(out, 0);
		StreamWriteLE<uint32_t>(out, 256);                    // biClrUsed
		StreamWriteLE<uint32_t>(out, 0);                      // biClrImportant

		// Color table (256 x RGBQUAD: B, G, R, 0)
		uint8_t quad[4];
		for (int i = 0; i < 256; ++i) {
			uint32_t cref = sheet.palette[i];
			quad[0] = static_cast<uint8_t>((cref >> 16) & 0xFF); // B
			quad[1] = static_cast<uint8_t>((cref >> 8) & 0xFF);  // G
			quad[2] = static_cast<uint8_t>(cref & 0xFF);         // R
			quad[3] = 0;
			out.write(reinterpret_cast<const char*>(quad), 4);
		}

		// Pixel data (bottom-up rows, 4-byte padded)
		const uint8_t pad_bytes[3] = { 0, 0, 0 };
		for (int y = sheet.height - 1; y >= 0; --y) {
			out.write(reinterpret_cast<const char*>(sheet.indices.data() + static_cast<size_t>(y) * w), w);
			if (padding > 0) {
				out.write(reinterpret_cast<const char*>(pad_bytes), padding);
			}
		}

		return out.good();
	}

	std::string FormatDestinyNumber(std::string_view spec, const Destiny::Value& val, bool decimal_comma) {
		if (spec.empty()) return val.ToString();
		char code = static_cast<char>(std::tolower(static_cast<unsigned char>(spec[0])));
		size_t p = 1;
		int min_int = 0, scale = -1;
		if (p < spec.size() && std::isdigit(static_cast<unsigned char>(spec[p]))) {
			size_t s = p;
			while (p < spec.size() && std::isdigit(static_cast<unsigned char>(spec[p]))) ++p;
			min_int = std::min(16, std::atoi(std::string(spec.substr(s, p - s)).c_str()));
		}
		if (p < spec.size() && spec[p] == '.') {
			if (code == 'd') return "";
			++p;
			if (p < spec.size() && std::isdigit(static_cast<unsigned char>(spec[p]))) {
				size_t s = p;
				while (p < spec.size() && std::isdigit(static_cast<unsigned char>(spec[p]))) ++p;
				scale = std::min(16, std::atoi(std::string(spec.substr(s, p - s)).c_str()));
			}
		}
		if (code == 'd') {
			int64_t ival = val.IsFloat() ? std::llround(val.ToFloat()) : val.ToInt();
			return min_int > 0 ? fmt::format("{:0{}d}", ival, min_int) : std::to_string(ival);
		}
		if (code == 'f') {
			double dval = val.ToFloat();
			std::string formatted = (scale >= 0) ? fmt::format("{:.{}f}", dval, scale) : Destiny::Value(dval).ToString();
			if (min_int > 0) {
				size_t dot_pos = formatted.find('.');
				size_t int_len = (dot_pos == std::string::npos) ? formatted.size() : dot_pos;
				bool neg = (!formatted.empty() && formatted[0] == '-');
				size_t digit_len = neg ? int_len - 1 : int_len;
				if (static_cast<int>(digit_len) < min_int) {
					formatted.insert(neg ? 1 : 0, static_cast<size_t>(min_int) - digit_len, '0');
				}
			}
			if (decimal_comma) std::replace(formatted.begin(), formatted.end(), '.', ',');
			return formatted;
		}
		return val.ToString();
	}

	int UnicodeToCp1252Byte(char32_t cp) {
		if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF)) {
			return static_cast<int>(cp);
		}
		switch (cp) {
			case 0x20AC: return 0x80;
			case 0x201A: return 0x82;
			case 0x0192: return 0x83;
			case 0x201E: return 0x84;
			case 0x2026: return 0x85;
			case 0x2020: return 0x86;
			case 0x2021: return 0x87;
			case 0x02C6: return 0x88;
			case 0x2030: return 0x89;
			case 0x0160: return 0x8A;
			case 0x2039: return 0x8B;
			case 0x0152: return 0x8C;
			case 0x017D: return 0x8E;
			case 0x2018: return 0x91;
			case 0x2019: return 0x92;
			case 0x201C: return 0x93;
			case 0x201D: return 0x94;
			case 0x2022: return 0x95;
			case 0x2013: return 0x96;
			case 0x2014: return 0x97;
			case 0x02DC: return 0x98;
			case 0x2122: return 0x99;
			case 0x0161: return 0x9A;
			case 0x203A: return 0x9B;
			case 0x0153: return 0x9C;
			case 0x017E: return 0x9E;
			case 0x0178: return 0x9F;
			default: return '?';
		}
	}

	size_t StringLengthCp1252(std::string_view utf8) {
		size_t count = 0;
		for (unsigned char c : utf8) {
			if ((c & 0xC0) != 0x80) {
				++count;
			}
		}
		return count;
	}

	int Cp1252ByteAt(std::string_view utf8, size_t target_idx) {
		const char* p = utf8.data();
		const char* end = p + utf8.size();
		size_t i = 0;
		while (p < end) {
			auto ret = Utils::UTF8Next(p, end);
			if (ret.ch == 0) {
				break;
			}
			if (i == target_idx) {
				return UnicodeToCp1252Byte(ret.ch);
			}
			p = ret.next;
			++i;
		}
		return -1;
	}

	std::string Utf8ToCp1252(std::string_view utf8) {
		bool all_ascii = true;
		for (unsigned char c : utf8) {
			if (c >= 0x80) {
				all_ascii = false;
				break;
			}
		}
		if (all_ascii) {
			return std::string(utf8);
		}
		std::string out;
		out.reserve(utf8.size());
		const char* p = utf8.data();
		const char* end = p + utf8.size();
		while (p < end) {
			auto ret = Utils::UTF8Next(p, end);
			if (ret.ch == 0) {
				break;
			}
			out.push_back(static_cast<char>(UnicodeToCp1252Byte(ret.ch)));
			p = ret.next;
		}
		return out;
	}

	std::string Cp1252ToUtf8(std::string_view bytes) {
		bool all_ascii = true;
		for (unsigned char b : bytes) {
			if (b >= 0x80) {
				all_ascii = false;
				break;
			}
		}
		if (all_ascii) {
			return std::string(bytes);
		}
		static constexpr char32_t kCp1252Ext[32] = {
			0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
			0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
			0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
			0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178
		};
		std::u32string u32;
		u32.reserve(bytes.size());
		for (unsigned char b : bytes) {
			if (b >= 0x80 && b <= 0x9F) {
				u32.push_back(kCp1252Ext[b - 0x80]);
			} else {
				u32.push_back(static_cast<char32_t>(b));
			}
		}
		return Utils::EncodeUTF(u32);
	}

	bool IsValidUtf8(std::string_view s) {
		const size_t n = s.size();
		size_t i = 0;
		while (i < n) {
			unsigned char c = static_cast<unsigned char>(s[i]);
			if (c < 0x80) {
				++i;
			} else if ((c & 0xE0) == 0xC0) {
				if (c < 0xC2 || i + 1 >= n) return false;
				unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
				if ((c1 & 0xC0) != 0x80) return false;
				i += 2;
			} else if ((c & 0xF0) == 0xE0) {
				if (i + 2 >= n) return false;
				unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
				unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
				if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) return false;
				if (c == 0xE0 && c1 < 0xA0) return false;
				if (c == 0xED && c1 >= 0xA0) return false;
				i += 3;
			} else if ((c & 0xF8) == 0xF0) {
				if (c > 0xF4 || i + 3 >= n) return false;
				unsigned char c1 = static_cast<unsigned char>(s[i + 1]);
				unsigned char c2 = static_cast<unsigned char>(s[i + 2]);
				unsigned char c3 = static_cast<unsigned char>(s[i + 3]);
				if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) return false;
				if (c == 0xF0 && c1 < 0x90) return false;
				if (c == 0xF4 && c1 >= 0x90) return false;
				i += 4;
			} else {
				return false;
			}
		}
		return true;
	}

	std::string SanitizeToUtf8(std::string_view s) {
		if (IsValidUtf8(s)) {
			return std::string(s);
		}
		return Cp1252ToUtf8(s);
	}

	bool CheckArithmeticOperand(Game_Destiny& host, const Destiny::Value& v) {
		if (v.IsBool()) { host.RecordError(Destiny::ERROR_CALCSWITCH); return false; }
		if (v.IsString()) { host.RecordError(Destiny::ERROR_CALCSTRING); return false; }
		if (v.IsNil()) { host.RecordError(Destiny::ERROR_NOVALUE); return false; }
		return true;
	}

	bool CheckBinaryOperand(Game_Destiny& host, const Destiny::Value& v) {
		if (v.IsFloat()) { host.RecordError(Destiny::ERROR_BINARYFLOAT); return false; }
		if (v.IsBool()) { host.RecordError(Destiny::ERROR_CALCSWITCH); return false; }
		if (v.IsString()) { host.RecordError(Destiny::ERROR_CALCSTRING); return false; }
		if (v.IsNil()) { host.RecordError(Destiny::ERROR_NOVALUE); return false; }
		return true;
	}

	bool AreValuesComparable(const Destiny::Value& a, const Destiny::Value& b) {
		if (a.IsString() || b.IsString()) return a.IsString() && b.IsString();
		if (a.IsBool() || b.IsBool()) return a.IsBool() && b.IsBool();
		return a.IsNumeric() && b.IsNumeric();
	}

	bool SaveDestinyData(Game_Destiny& host, int slot, std::string_view mask) {
		if (slot <= 0) { host.RecordError(Destiny::ERROR_VALUE); return false; }
		uint32_t flags = 0;
		if (mask.empty()) {
			flags = 0b11111;
		} else {
			for (char ch : mask) {
				char u = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
				if (u == 'L') flags |= 0b10000;
				else if (u == 'E') flags |= 0b01000;
				else if (u == 'D') flags |= 0b00100;
				else if (u == 'F') flags |= 0b00010;
				else if (u == 'A') flags |= 0b00001;
			}
		}
		std::string filename = fmt::format("Save{:02d}.dsd", slot);
		auto out = FileFinder::OpenWrite(filename);
		if (!out) { host.RecordError(Destiny::ERROR_CANTACCESSFILE); return false; }

		const char magic[4] = { 'D', 'S', 'D', '\0' };
		uint32_t ver_major = host.GetDllVersion().ver_major;
		uint32_t ver_minor = host.GetDllVersion().ver_minor;
		out.write(magic, 4);
		StreamWriteLE<uint32_t>(out, ver_major);
		StreamWriteLE<uint32_t>(out, ver_minor);
		StreamWriteLE<uint32_t>(out, flags);

		if (flags & 0b10000) {
			StreamWriteLE<uint32_t>(out, static_cast<uint32_t>(host.EffectiveLanguage()));
		}
		if (flags & 0b01000) {
			StreamWriteLE<uint32_t>(out, host.IsErrorsDisabled() ? 1u : 0u);
			StreamWriteLE<uint32_t>(out, host.IsResumeOnError() ? 1u : 0u);
			StreamWriteLE<uint32_t>(out, static_cast<uint32_t>(host.GetLastError()));
			uint32_t err_cnt = static_cast<uint32_t>(Destiny::MAX_ERROR_COUNT);
			uint8_t bitmap[Destiny::MAX_ERROR_COUNT] = {};
			for (int i = 0; i < Destiny::MAX_ERROR_COUNT; ++i) {
				bitmap[i] = host.IsErrorEnabled(i) ? 1 : 0;
			}
			StreamWriteLE<uint32_t>(out, err_cnt);
			out.write(reinterpret_cast<const char*>(bitmap), err_cnt);
		}
		if (flags & 0b00100) {
			const auto& d = host.GetDwords();
			uint32_t cnt = d.size() > 1 ? static_cast<uint32_t>(d.size() - 1) : 0u;
			StreamWriteLE<uint32_t>(out, cnt);
			for (uint32_t i = 1; i <= cnt; ++i) {
				StreamWriteLE<int32_t>(out, static_cast<int32_t>(d[i]));
			}
		}
		if (flags & 0b00010) {
			const auto& f = host.GetFloats();
			uint32_t cnt = f.size() > 1 ? static_cast<uint32_t>(f.size() - 1) : 0u;
			StreamWriteLE<uint32_t>(out, cnt);
			for (uint32_t i = 1; i <= cnt; ++i) {
				StreamWriteLE<double>(out, f[i]);
			}
		}
		if (flags & 0b00001) {
			const auto& s = host.GetStrings();
			uint32_t cnt = s.size() > 1 ? static_cast<uint32_t>(s.size() - 1) : 0u;
			StreamWriteLE<uint32_t>(out, cnt);
			for (uint32_t i = 1; i <= cnt; ++i) {
				uint32_t slen = static_cast<uint32_t>(s[i].size());
				StreamWriteLE<uint32_t>(out, slen);
				if (slen > 0) {
					out.write(s[i].data(), static_cast<std::streamsize>(slen));
				}
			}
		}
		if (!out.good()) { host.RecordError(Destiny::ERROR_CANTACCESSFILE); return false; }
		return true;
	}

	bool LoadDestinyData(Game_Destiny& host, int slot) {
		if (slot <= 0) { host.RecordError(Destiny::ERROR_VALUE); return false; }
		std::string filename = fmt::format("Save{:02d}.dsd", slot);
		auto in = FileFinder::Save().OpenInputStream(filename);
		if (!in) in = FileFinder::Game().OpenFile(filename);
		if (!in) { host.RecordError(Destiny::ERROR_CANTACCESSFILE); return false; }

		char magic[4] = {};
		uint32_t ver_major = 0, ver_minor = 0;
		in.read(magic, 4);
		if (!StreamReadLE<uint32_t>(in, ver_major) || !StreamReadLE<uint32_t>(in, ver_minor) ||
			std::memcmp(magic, "DSD\0", 4) != 0) {
			host.RecordError(Destiny::ERROR_CANTACCESSFILE);
			return false;
		}

		uint32_t flags = 0;
		bool is_v1 = false;
		uint32_t host_minor = host.GetDllVersion().ver_minor;
		if (ver_major == 1 && ver_minor == 0) {
			flags = 0b11111;
			is_v1 = true;
		} else if (ver_major == 2 && (ver_minor == 0 || ver_minor == host_minor)) {
			if (!StreamReadLE<uint32_t>(in, flags) || flags >= 0b100000) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
		} else {
			host.RecordError(Destiny::ERROR_CANTACCESSFILE);
			return false;
		}

		uint32_t loc_lang = 0;
		if (flags & 0b10000) {
			if (!StreamReadLE<uint32_t>(in, loc_lang) || loc_lang > 1) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
		}

		uint32_t loc_sc = 0, loc_dc = 0, loc_fc = 0;
		if (is_v1) {
			if (!StreamReadLE<uint32_t>(in, loc_sc) ||
				!StreamReadLE<uint32_t>(in, loc_dc) ||
				!StreamReadLE<uint32_t>(in, loc_fc)) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
		}

		uint32_t loc_err_dis = 0, loc_err_res = 0, loc_err_last = 0;
		std::array<bool, Destiny::MAX_ERROR_COUNT> loc_bitmap;
		loc_bitmap.fill(true);
		if (flags & 0b01000) {
			if (!StreamReadLE<uint32_t>(in, loc_err_dis) ||
				!StreamReadLE<uint32_t>(in, loc_err_res) ||
				!StreamReadLE<uint32_t>(in, loc_err_last)) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			uint32_t err_cnt = 49;
			if (!is_v1) {
				if (!StreamReadLE<uint32_t>(in, err_cnt) || err_cnt > static_cast<uint32_t>(Destiny::MAX_ERROR_COUNT)) {
					host.RecordError(Destiny::ERROR_CANTACCESSFILE);
					return false;
				}
			}
			std::vector<uint8_t> raw_bm(err_cnt, 1);
			in.read(reinterpret_cast<char*>(raw_bm.data()), err_cnt);
			if (!in.good()) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			for (uint32_t i = 0; i < err_cnt; ++i) {
				loc_bitmap[i] = (raw_bm[i] != 0);
			}
		}

		std::vector<int> loc_dwords;
		if (flags & 0b00100) {
			if (!is_v1 && !StreamReadLE<uint32_t>(in, loc_dc)) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			if (loc_dc > 10000000u) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			loc_dwords.assign(loc_dc + 1, 0);
			for (uint32_t i = 1; i <= loc_dc; ++i) {
				int32_t v = 0;
				if (!StreamReadLE<int32_t>(in, v)) {
					host.RecordError(Destiny::ERROR_CANTACCESSFILE);
					return false;
				}
				loc_dwords[i] = v;
			}
		}

		std::vector<double> loc_floats;
		if (flags & 0b00010) {
			if (!is_v1 && !StreamReadLE<uint32_t>(in, loc_fc)) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			if (loc_fc > 10000000u) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			loc_floats.assign(loc_fc + 1, 0.0);
			for (uint32_t i = 1; i <= loc_fc; ++i) {
				if (!StreamReadLE<double>(in, loc_floats[i])) {
					host.RecordError(Destiny::ERROR_CANTACCESSFILE);
					return false;
				}
			}
		}

		std::vector<std::string> loc_strings;
		if (flags & 0b00001) {
			if (!is_v1 && !StreamReadLE<uint32_t>(in, loc_sc)) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			if (loc_sc > 10000000u) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
			loc_strings.resize(loc_sc + 1);
			for (uint32_t i = 1; i <= loc_sc; ++i) {
				uint32_t slen = 0;
				if (!StreamReadLE<uint32_t>(in, slen) || slen > 16u * 1024u * 1024u) {
					host.RecordError(Destiny::ERROR_CANTACCESSFILE);
					return false;
				}
				if (slen > 0) {
					loc_strings[i].resize(slen);
					in.read(loc_strings[i].data(), static_cast<std::streamsize>(slen));
				}
			}
			if (!in.good()) {
				host.RecordError(Destiny::ERROR_CANTACCESSFILE);
				return false;
			}
		}

		if (flags & 0b10000) host.SetLanguage(static_cast<int>(loc_lang));
		if (flags & 0b01000) {
			host.SetErrorsDisabled(loc_err_dis != 0);
			host.SetResumeOnError(loc_err_res != 0);
			host.ClearLastError();
			if (loc_err_last != 0) {
				bool prev_dis = host.IsErrorsDisabled();
				host.SetErrorsDisabled(true);
				host.RecordError(static_cast<int>(loc_err_last));
				host.SetErrorsDisabled(prev_dis);
			}
			for (int i = 0; i < Destiny::MAX_ERROR_COUNT; ++i) host.SetErrorEnabled(i, loc_bitmap[i]);
		}
		if (flags & 0b00100) host.GetDwords() = std::move(loc_dwords);
		if (flags & 0b00010) host.GetFloats() = std::move(loc_floats);
		if (flags & 0b00001) host.GetStrings() = std::move(loc_strings);
		return true;
	}
} // namespace

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Value & AuroraSheet Implementations
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace Destiny {

bool Value::ToBool() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:    return _intVal != 0;
		case ValueType::Float:  return _floatVal != 0.0;
		case ValueType::String: return !_strVal.empty() && _strVal != "0" && _strVal != "false";
		case ValueType::Nil:
		default:                return false;
	}
}

int64_t Value::ToInt() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:    return _intVal;
		case ValueType::Float:  return static_cast<int64_t>(_floatVal);
		case ValueType::String:
			try { return std::stoll(_strVal, nullptr, 0); } catch (...) { return 0; }
		case ValueType::Nil:
		default:                return 0;
	}
}

double Value::ToFloat() const {
	switch (_type) {
		case ValueType::Bool:
		case ValueType::Int:    return static_cast<double>(_intVal);
		case ValueType::Float:  return _floatVal;
		case ValueType::String:
			try { return std::stod(_strVal); } catch (...) { return 0.0; }
		case ValueType::Nil:
		default:                return 0.0;
	}
}

std::string Value::ToString() const {
	switch (_type) {
		case ValueType::Bool:   return _intVal ? "1" : "0";
		case ValueType::Int:    return std::to_string(_intVal);
		case ValueType::Float: {
			std::string s = std::to_string(_floatVal);
			s.erase(s.find_last_not_of('0') + 1, std::string::npos);
			if (!s.empty() && s.back() == '.') s.pop_back();
			return s;
		}
		case ValueType::String: return _strVal;
		case ValueType::Nil:
		default:                return "";
	}
}

void AuroraSheet::Create(int w, int h, bool is_indexed, bool use_transparency, bool alloc_bitmap) {
	width = std::max(1, w);
	height = std::max(1, h);
	indexed = is_indexed;
	has_palette = false;
	dirty = !alloc_bitmap;
	transparent = use_transparency;
	palette.fill(0);
	if (indexed) {
		indices.assign(static_cast<size_t>(width) * height, 0);
	} else {
		indices.clear();
	}
	if (alloc_bitmap) {
		bitmap = Bitmap::Create(width, height, transparent);
		bitmap->Clear();
		bitmap->SetId(fmt::format("AuroraSheet:create:{}", ++version));
	} else {
		bitmap.reset();
	}
}

void AuroraSheet::InitFromBitmap(const Bitmap& src, bool is_indexed, bool use_transparency) {
	width = src.GetWidth();
	height = src.GetHeight();
	indexed = is_indexed;
	transparent = use_transparency;
	has_palette = indexed;
	dirty = false;
	palette.fill(0);

	bitmap = Bitmap::Create(width, height, transparent);
	bitmap->Clear();
	bitmap->BlitFast(0, 0, src, src.GetRect(), Opacity::Opaque());
	bitmap->SetId(fmt::format("AuroraSheet:init:{}", ++version));

	if (!indexed) {
		indices.clear();
		return;
	}

	indices.assign(static_cast<size_t>(width) * height, 0);
	int used_colors = 1;
	std::unordered_map<uint32_t, uint8_t> color_cache;
	color_cache.reserve(256);

	for (int y = 0; y < height; ++y) {
		uint8_t* dst_row = indices.data() + static_cast<size_t>(y) * width;
		for (int x = 0; x < width; ++x) {
			Color c = src.GetColorAt(x, y);
			if (transparent && c.alpha == 0) {
				dst_row[x] = 0;
			} else {
				uint32_t cref = ColorToColorRef(c);
				auto it = color_cache.find(cref);
				if (it != color_cache.end()) {
					dst_row[x] = it->second;
				} else {
					uint8_t idx = FindOrAddPaletteColor(*this, cref, used_colors);
					color_cache.emplace(cref, idx);
					dst_row[x] = idx;
				}
			}
		}
	}
}

BitmapRef AuroraSheet::CloneBitmapForUpdate() const {
	BitmapRef next = Bitmap::Create(width, height, transparent);
	next->Clear();
	if (bitmap) {
		next->BlitFast(0, 0, *bitmap, bitmap->GetRect(), Opacity::Opaque());
	}
	return next;
}

void AuroraSheet::FlushPalette(int handle) {
	if (!indexed || width <= 0 || height <= 0) {
		return;
	}

	bitmap = Bitmap::Create(width, height, transparent);
	if (!bitmap || !bitmap->pixels()) {
		return;
	}
	bitmap->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));

	uint8_t* dst = static_cast<uint8_t*>(bitmap->pixels());
	int pitch = bitmap->pitch();
	const auto& fmt = Bitmap::pixel_format;

	uint32_t lut[256];
	for (int i = 0; i < 256; ++i) {
		if (transparent && i == 0) {
			lut[i] = 0;
		} else {
			uint32_t cref = palette[i];
			lut[i] = fmt.rgba_to_uint32_t(
				static_cast<uint8_t>(cref & 0xFF),
				static_cast<uint8_t>((cref >> 8) & 0xFF),
				static_cast<uint8_t>((cref >> 16) & 0xFF),
				255
			);
		}
	}

	const uint8_t* idx_ptr = indices.data();
	for (int y = 0; y < height; ++y) {
		uint32_t* row = reinterpret_cast<uint32_t*>(dst + y * pitch);
		const uint8_t* src_row = idx_ptr + static_cast<size_t>(y) * width;
		for (int x = 0; x < width; ++x) {
			row[x] = lut[src_row[x]];
		}
	}
	dirty = false;
}

void AuroraSheet::FillRect(int x1, int y1, int x2, int y2, uint32_t color, int handle) {
	int rx1 = std::max(0, std::min(x1, x2));
	int ry1 = std::max(0, std::min(y1, y2));
	int rx2 = std::min(width, std::max(x1, x2));
	int ry2 = std::min(height, std::max(y1, y2));
	if (rx1 >= rx2 || ry1 >= ry2) return;

	if (indexed) {
		uint8_t idx = static_cast<uint8_t>(color & 0xFF);
		for (int y = ry1; y < ry2; ++y) {
			std::fill(
				indices.begin() + static_cast<size_t>(y) * width + rx1,
				indices.begin() + static_cast<size_t>(y) * width + rx2,
				idx
			);
		}
		dirty = true;
	} else if (bitmap) {
		BitmapRef next = CloneBitmapForUpdate();
		Rect r(rx1, ry1, rx2 - rx1, ry2 - ry1);
		if (transparent && color == 0) next->ClearRect(r);
		else next->FillRect(r, ColorRefToColor(color, 255));
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

void AuroraSheet::BltRect(int dx, int dy, const AuroraSheet& src, int sx1, int sy1, int sx2, int sy2, int trans_color, int handle) {
	int sw = sx2 - sx1;
	int sh = sy2 - sy1;
	if (sw <= 0 || sh <= 0 || !src.bitmap) return;

	if (indexed && src.indexed) {
		if (!has_palette && src.has_palette) {
			palette = src.palette;
			has_palette = true;
		}
		for (int y = 0; y < sh; ++y) {
			int sy = sy1 + y;
			int ty = dy + y;
			if (sy < 0 || sy >= src.height || ty < 0 || ty >= height) {
				continue;
			}
			for (int x = 0; x < sw; ++x) {
				int sx = sx1 + x;
				int tx = dx + x;
				if (sx < 0 || sx >= src.width || tx < 0 || tx >= width) {
					continue;
				}
				uint8_t idx = src.indices[static_cast<size_t>(sy) * src.width + sx];
				if (trans_color >= 0 && idx == static_cast<uint8_t>(trans_color & 0xFF)) {
					continue;
				}
				indices[static_cast<size_t>(ty) * width + tx] = idx;
			}
		}
		dirty = true;
	} else if (bitmap) {
		BitmapRef next = CloneBitmapForUpdate();
		if (trans_color >= 0) {
			uint32_t key = static_cast<uint32_t>(trans_color);
			for (int y = 0; y < sh; ++y) {
				int sy = sy1 + y;
				int ty = dy + y;
				if (sy < 0 || sy >= src.height || ty < 0 || ty >= height) {
					continue;
				}
				for (int x = 0; x < sw; ++x) {
					int sx = sx1 + x;
					int tx = dx + x;
					if (sx < 0 || sx >= src.width || tx < 0 || tx >= width) {
						continue;
					}
					Color c = src.bitmap->GetColorAt(sx, sy);
					if (ColorToColorRef(c) == key || (src.transparent && c.alpha == 0)) {
						continue;
					}
					next->FillRect(Rect(tx, ty, 1, 1), c);
				}
			}
		} else {
			Rect src_rect(sx1, sy1, sw, sh);
			int cx1 = std::max(0, dx), cy1 = std::max(0, dy);
			int cx2 = std::min(width, dx + sw), cy2 = std::min(height, dy + sh);
			if (cx1 < cx2 && cy1 < cy2) {
				next->ClearRect(Rect(cx1, cy1, cx2 - cx1, cy2 - cy1));
			}
			next->Blit(dx, dy, *src.bitmap, src_rect, Opacity::Opaque());
		}
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

void AuroraSheet::CopyPalette(const AuroraSheet& src, int /*handle*/) {
	palette = src.palette;
	has_palette = true;
	dirty = true;
}

uint32_t AuroraSheet::GetPixel(int x, int y) const {
	if (x < 0 || x >= width || y < 0 || y >= height) return 0;
	if (indexed) return indices[static_cast<size_t>(y) * width + x];
	if (bitmap) return ColorToColorRef(bitmap->GetColorAt(x, y));
	return 0;
}

void AuroraSheet::SetPixel(int x, int y, uint32_t color, int handle) {
	if (x < 0 || x >= width || y < 0 || y >= height) return;
	if (indexed) {
		indices[static_cast<size_t>(y) * width + x] = static_cast<uint8_t>(color & 0xFF);
		dirty = true;
	} else if (bitmap) {
		BitmapRef next = CloneBitmapForUpdate();
		if (transparent && color == 0) next->ClearRect(Rect(x, y, 1, 1));
		else next->FillRect(Rect(x, y, 1, 1), ColorRefToColor(color, 255));
		next->SetId(fmt::format("AuroraSheet:{}:v{}", handle, ++version));
		bitmap = std::move(next);
	}
}

} // namespace Destiny

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Game_Destiny Core & Subsystem Methods
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

Game_Destiny::Game_Destiny() : _interpreter() {
	_dllVersion = {};
	_gameVersion = {};
	_language = Destiny::Language::DEUTSCH;
	_extra = 0U;
	_trueColor = 0U;
	_decimalComma = false;
	_rm2k3 = false;
	_protect = false;
	_error_bitmap.fill(true);
}

Game_Destiny::~Game_Destiny() {
	Terminate();
}

void Game_Destiny::Load() {
	if (!FileFinder::Game().Exists(DESTINY_DLL)) {
		return;
	}

	uint32_t dll_version = 0x20000;
	uint32_t language = Destiny::Language::ENGLISH;
	uint32_t game_version = Player::IsRPG2k3() ? 0x20030109 : 0x20000107;
	uint32_t extra = 0x01;
	uint32_t dword_size = 50000;
	uint32_t float_size = 50000;
	uint32_t string_size = 50000;

#ifndef EMSCRIPTEN
	Filesystem_Stream::InputStream exe = FileFinder::Game().OpenFile(EXE_NAME);
	if (exe) {
		exe.seekg(0x00030689, std::ios_base::beg);
		if (exe.good()) {
			uint32_t str_sz = 0, flt_sz = 0, dwd_sz = 0, read_extra = 0, read_ver = 0, read_lang = 0, read_dll = 0;
			exe.read(reinterpret_cast<char*>(&str_sz), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&flt_sz), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&dwd_sz), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_extra), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_ver), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_lang), 4);
			exe.seekg(1, std::ios_base::cur);
			exe.read(reinterpret_cast<char*>(&read_dll), 4);

			uint32_t major = read_ver >> 16;
			if (exe.good() && (major == 0x2000 || major == 0x2003)) {
				string_size = str_sz;
				float_size = flt_sz;
				dword_size = dwd_sz;
				extra = read_extra;
				game_version = read_ver;
				language = read_lang;
				dll_version = read_dll;
			}
		}
	}
#endif

	Initialize(dll_version, language, game_version, extra, dword_size, float_size, string_size);
}

void Game_Destiny::Initialize(
	uint32_t dllVersion,
	uint32_t language,
	uint32_t gameVersion,
	uint32_t extra,
	uint32_t dwordSize,
	uint32_t floatSize,
	uint32_t stringSize
) {
	_dllVersion = Destiny::Version(dllVersion ? dllVersion : 0x20000);
	_gameVersion = Destiny::Version(gameVersion ? gameVersion : (Player::IsRPG2k3() ? 0x20030109 : 0x20000107));
	_language = (language <= 1) ? static_cast<Destiny::Language>(language) : Destiny::Language::ENGLISH;
	_extra = extra;
	_decimalComma = (_language == Destiny::Language::DEUTSCH);

	_language_override.reset();
	_decimal_comma_override.reset();
	_errors_disabled = false;
	_errors_resume = false;
	_last_error = 0;
	_error_bitmap.fill(true);
	_prev_key_state.fill(false);
	_last_key_pressed = 0;
	_paused_scripts.clear();
	_dirty_sheets.clear();
	_debugger_output.clear();

	EvaluateExtraFlags();
	CheckVersionInfo();

	dwordSize = std::clamp(dwordSize, 50000u, 10000000u);
	floatSize = std::clamp(floatSize, 50000u, 10000000u);
	stringSize = std::clamp(stringSize, 50000u, 10000000u);

	// 1-based indexing: index 0 is unused dummy
	_dwords.assign(dwordSize + 1, 0);
	_floats.assign(floatSize + 1, 0.0);
	_strings.assign(stringSize + 1, std::string());

	Output::Debug("[Destiny] Initialized. Language: {}, DLL: {}, RM2k3: {}, Extra: 0x{:X}, Protect: {}",
		_decimalComma ? "DE" : "EN", _dllVersion.toString(), _rm2k3, _extra, _protect);
}

void Game_Destiny::Terminate() {
	CloseAllFiles();
	CloseAllSockets();
	CloseAllSearches();

	_dwords.clear();
	_floats.clear();
	_strings.clear();
	_sheets.clear();
	_picture_actions.clear();
	_interpreter.Clear();

	_last_error = 0;
	_errors_disabled = false;
	_errors_resume = false;
	_language_override.reset();
	_decimal_comma_override.reset();
	_prev_key_state.fill(false);
	_last_key_pressed = 0;
	_paused_scripts.clear();
	_dirty_sheets.clear();
	_debugger_output.clear();
	Input::ClearSimulatedKeys();
}

void Game_Destiny::Update() {
#ifndef EMSCRIPTEN
	for (auto& [idx, meta] : _client_metas) {
		(void)meta;
		PumpClientSocket(idx);
	}
#endif
}

void Game_Destiny::EvaluateExtraFlags() {
	_trueColor = (_extra & Destiny::DF_TRUECOLOR) << 9;
	_protect = (_extra & Destiny::DF_PROTECT) != 0;
}

void Game_Destiny::CheckVersionInfo() {
	uint32_t game_version_major = _gameVersion.ver_major;
	if (game_version_major != 0x2000 && game_version_major != 0x2003) {
		_gameVersion = Destiny::Version(Player::IsRPG2k3() ? 0x20030109 : 0x20000107);
	}
	_rm2k3 = (_gameVersion.ver_major == 0x2003);
}

int Game_Destiny::GetDword(int idx) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _dwords.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return 0;
	}
	return _dwords[idx];
}

void Game_Destiny::SetDword(int idx, int val) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _dwords.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return;
	}
	_dwords[idx] = val;
}

double Game_Destiny::GetFloat(int idx) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _floats.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return 0.0;
	}
	return _floats[idx];
}

void Game_Destiny::SetFloat(int idx, double val) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _floats.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return;
	}
	_floats[idx] = val;
}

std::string Game_Destiny::GetStringVal(int idx) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _strings.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return "";
	}
	return _strings[idx];
}

void Game_Destiny::SetStringVal(int idx, std::string val) {
	if (idx <= 0 || static_cast<size_t>(idx) >= _strings.size()) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return;
	}
	_strings[idx] = std::move(val);
}

Destiny::Value Game_Destiny::EvaluateExpression(std::string_view expr, int calling_event_id) {
	if (expr.empty()) return Destiny::Value();
	return _interpreter.Evaluate(expr, *this, calling_event_id);
}

int Game_Destiny::EffectiveLanguage() const {
	if (_language_override.has_value()) return *_language_override;
	return static_cast<int>(_language);
}

bool Game_Destiny::EffectiveDecimalComma() const {
	if (_decimal_comma_override.has_value()) return *_decimal_comma_override;
	return _decimalComma;
}

void Game_Destiny::SetLanguage(int lang) {
	if (lang < 0 || lang > 1) {
		RecordError(Destiny::ERROR_VALUE);
		return;
	}
	_language = static_cast<Destiny::Language>(lang);
	_language_override = lang;
	_decimalComma = (lang == Destiny::Language::DEUTSCH);
	_decimal_comma_override = _decimalComma;
}

void Game_Destiny::SetDecimalComma(bool comma) {
	_decimalComma = comma;
	_decimal_comma_override = comma;
}

void Game_Destiny::RecordError(int code) {
	_last_error = code;
	if (!_errors_disabled && IsErrorEnabled(code)) {
		Output::Warning("[Destiny] {}", GetErrorTitle(code));
	}
}

std::string Game_Destiny::GetErrorTitle(int code) const {
	return GetDestinyErrorTitle(code, EffectiveLanguage() == Destiny::Language::DEUTSCH);
}

std::string Game_Destiny::GetErrorMessage(int code) const {
	int idx = (code >= 0 && code < Destiny::MAX_ERROR_COUNT) ? code : Destiny::ERROR_UNKNOWN;
	bool german = (EffectiveLanguage() == Destiny::Language::DEUTSCH);
	const auto& item = kDestinyErrorItems[idx];
	return german ? item.message_de : item.message_en;
}

bool Game_Destiny::IsErrorEnabled(int code) const {
	if (code < 0 || code >= Destiny::MAX_ERROR_COUNT) return false;
	return _error_bitmap[code];
}

void Game_Destiny::SetErrorEnabled(int code, bool en) {
	if (code >= 0 && code < Destiny::MAX_ERROR_COUNT) {
		_error_bitmap[code] = en;
	}
}

void Game_Destiny::EnableAllErrors() {
	_error_bitmap.fill(true);
}

void Game_Destiny::DisableAllErrors() {
	_error_bitmap.fill(false);
}

Destiny::FileState* Game_Destiny::GetFile(int idx) {
	if (idx < 0 || idx >= 1024) {
		RecordError(Destiny::ERROR_ARRAYBOUND);
		return nullptr;
	}
	return &_open_files[idx];
}

bool Game_Destiny::FlushFile(Destiny::FileState& fs) {
	if (!fs.is_open || !fs.can_write || !fs.dirty) return true;
	auto out = FileFinder::OpenWrite(fs.filename);
	if (!out) return false;
	if (!fs.buffer.empty()) {
		out.write(reinterpret_cast<const char*>(fs.buffer.data()), static_cast<std::streamsize>(fs.buffer.size()));
	}
	fs.dirty = false;
	return out.good();
}

void Game_Destiny::CloseAllFiles() {
	for (auto& kv : _open_files) {
		if (kv.second.is_open) FlushFile(kv.second);
	}
	_open_files.clear();
}

Destiny::Socket* Game_Destiny::EnsureClientSlot(int idx) {
	if (idx < 0 || idx > 1024) return nullptr;
	if (static_cast<size_t>(idx) >= _sockets.size()) {
		size_t old_sz = _sockets.size();
		_sockets.resize(static_cast<size_t>(idx) + 1);
		for (size_t i = old_sz; i < _sockets.size(); ++i) _sockets[i].hSocket = -1;
	}
	return &_sockets[static_cast<size_t>(idx)];
}

Destiny::SocketMeta& Game_Destiny::GetClientMeta(int idx) {
	return _client_metas[idx];
}

void Game_Destiny::PumpClientSocket(int idx) {
#ifndef EMSCRIPTEN
	auto* sock = EnsureClientSlot(idx);
	auto& meta = _client_metas[idx];
	if (!sock || sock->hSocket < 0) return;

	if (meta.state == Destiny::STATE_CONNECTING) {
		fd_set wfds, efds;
		FD_ZERO(&wfds);
		FD_ZERO(&efds);
		FD_SET(sock->hSocket, &wfds);
		FD_SET(sock->hSocket, &efds);
		timeval tv{};
		int res = select(sock->hSocket + 1, nullptr, &wfds, &efds, &tv);
		if (res > 0) {
			int so_err = 0;
			socklen_t len = sizeof(so_err);
			if (getsockopt(sock->hSocket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &len) == 0 && so_err == 0 && FD_ISSET(sock->hSocket, &wfds)) {
				meta.state = Destiny::STATE_CONNECTED;
			} else {
				meta.state = Destiny::STATE_ERROR;
			}
		}
		return;
	}

	if (meta.state != Destiny::STATE_CONNECTED && meta.state != Destiny::STATE_CLOSING) return;

	if (meta.state == Destiny::STATE_CONNECTED && !sock->send_buffer.empty()) {
		if (!FlushSocketSendBuffer(*sock, meta)) {
			meta.state = Destiny::STATE_ERROR;
			return;
		}
	}

	SetSocketNonBlocking(sock->hSocket, true);
	uint8_t buf[4096];
	while (true) {
		int n = static_cast<int>(recv(sock->hSocket, reinterpret_cast<char*>(buf), sizeof(buf), 0));
		if (n > 0) {
			sock->buffer.insert(sock->buffer.end(), buf, buf + n);
		} else if (n == 0) {
			meta.closed_remotely = true;
			meta.state = sock->buffer.empty() ? Destiny::STATE_CLOSED : Destiny::STATE_CLOSING;
			break;
		} else {
			if (!IsSocketWouldBlock()) meta.state = Destiny::STATE_ERROR;
			break;
		}
	}
#else
	(void)idx;
#endif
}

void Game_Destiny::CloseClientSocket(int idx) {
	if (idx < 0 || static_cast<size_t>(idx) >= _sockets.size()) return;
#ifndef EMSCRIPTEN
	CloseNativeSocket(_sockets[idx].hSocket);
#else
	_sockets[idx].hSocket = -1;
#endif
	_sockets[idx].buffer.clear();
	_sockets[idx].send_buffer.clear();
	auto& meta = _client_metas[idx];
	meta.state = Destiny::STATE_CLOSED;
	meta.closed_remotely = false;
}

void Game_Destiny::CloseAllSockets() {
#ifndef EMSCRIPTEN
	CloseNativeSocket(_server_socket);
	for (auto& s : _sockets) CloseNativeSocket(s.hSocket);
#else
	_server_socket = -1;
#endif
	_sockets.clear();
	_client_metas.clear();
	_server_meta = {};
}

int Game_Destiny::CreateSearch(std::vector<std::string> matches) {
	int handle = _next_search_handle++;
	_active_searches[handle] = Destiny::DirectorySearchState{ std::move(matches), 0 };
	_last_search_handle = handle;
	return handle;
}

Destiny::DirectorySearchState* Game_Destiny::GetSearch(int handle) {
	auto it = _active_searches.find(handle);
	if (it == _active_searches.end() && handle == 0) it = _active_searches.find(_last_search_handle);
	return it != _active_searches.end() ? &it->second : nullptr;
}

void Game_Destiny::CloseSearch(int handle) {
	_active_searches.erase(handle);
	if (handle == _last_search_handle) {
		_last_search_handle = _active_searches.empty() ? 0 : _active_searches.begin()->first;
	}
}

void Game_Destiny::CloseAllSearches() {
	_active_searches.clear();
	_last_search_handle = 0;
	_dir_attributes.clear();
}

int Game_Destiny::GetDirAttribute(const std::string& path) {
	std::string norm = lcf::ReaderUtil::Normalize(FileFinder::MakeCanonical(Utils::ReplaceAll(path, "\\", "/"), 1));
	auto it = _dir_attributes.find(norm);
	if (it != _dir_attributes.end()) return it->second;
	if (FileFinder::Save().IsDirectory(norm, false) || FileFinder::Game().IsDirectory(norm, false)) return 0x10;
	if (FileFinder::Save().Exists(norm) || FileFinder::Game().Exists(norm)) return 0x20;
	return -1;
}

void Game_Destiny::SetDirAttribute(const std::string& path, int attr) {
	std::string norm = lcf::ReaderUtil::Normalize(FileFinder::MakeCanonical(Utils::ReplaceAll(path, "\\", "/"), 1));
	_dir_attributes[norm] = attr;
}

Destiny::PictureActionState& Game_Destiny::GetPictureAction(int id) {
	return _picture_actions[id];
}

void Game_Destiny::ErasePictureAction(int id) {
	_picture_actions.erase(id);
}

int Game_Destiny::PollTriggeredVirtualKey() {
	static const auto kVkMap = []() {
		std::array<Input::Keys::InputKey, 256> map{};
		map.fill(Input::Keys::NONE);
		for (int vk = 8; vk < 256; ++vk) {
			if (vk == 20 || vk == 144 || vk == 145) continue;
			if (vk == 0x10 || vk == 0x11 || vk == 0x12 || (vk >= 0xA0 && vk <= 0xA5)) continue;
			map[vk] = RuntimePatches::VirtualKeys::VirtualKeyToInputKey(vk);
		}
		return map;
	}();

	int triggered = 0;
	for (int vk = 8; vk < 256; ++vk) {
		Input::Keys::InputKey key = kVkMap[vk];
		if (key == Input::Keys::NONE) {
			continue;
		}
		bool down = Input::IsRawKeyPressed(key);
		if (down && !_prev_key_state[vk] && triggered == 0) {
			triggered = vk;
			_last_key_pressed = vk;
		}
		_prev_key_state[vk] = down;
	}
	return triggered;
}

Destiny::AuroraSheet* Game_Destiny::GetSheet(int handle) {
	auto it = _sheets.find(handle);
	return it != _sheets.end() ? &it->second : nullptr;
}

Destiny::AuroraSheet* Game_Destiny::GetOrCreateSheet(int handle) {
	if (auto* existing = GetSheet(handle)) return existing;
	if (handle <= 0) return nullptr;

	Destiny::AuroraSheet sheet;
	const bool is_indexed = true;

	if (handle == Destiny::FACESET_HANDLE) {
		std::string face_name = ToString(Main_Data::game_system->GetMessageFaceName());
		int face_idx = std::clamp(Main_Data::game_system->GetMessageFaceIndex(), 0, 15);
		bool flip = Main_Data::game_system->IsMessageFaceFlipped();

		Destiny::AuroraSheet full_sheet;
		bool loaded = false;
		if (!face_name.empty()) {
			auto is = FileFinder::OpenImage("FaceSet", face_name);
			loaded = LoadIndexedImage(is, true, full_sheet);
			if (!loaded) {
				if (BitmapRef src = Cache::Faceset(face_name)) {
					full_sheet.InitFromBitmap(*src, is_indexed, true);
					loaded = true;
				}
			}
		}
		sheet.Create(48, 48, is_indexed, true, false);
		if (loaded && full_sheet.width >= 48 && full_sheet.height >= 48) {
			sheet.palette = full_sheet.palette;
			sheet.has_palette = full_sheet.has_palette;
			int sx0 = (face_idx % 4) * 48;
			int sy0 = (face_idx / 4) * 48;
			for (int y = 0; y < 48; ++y) {
				int sy = sy0 + y;
				if (sy < 0 || sy >= full_sheet.height) continue;
				for (int x = 0; x < 48; ++x) {
					int sx = sx0 + (flip ? (47 - x) : x);
					if (sx < 0 || sx >= full_sheet.width) continue;
					sheet.indices[static_cast<size_t>(y) * 48 + x] =
						full_sheet.indices[static_cast<size_t>(sy) * full_sheet.width + sx];
				}
			}
		}
		sheet.FlushPalette(handle);
	} else if (handle >= 10000) {
		Game_Character* ch = ResolveCharacterFromHandle(handle);
		if (!ch) return nullptr;
		std::string sprite_name = (handle == 10000 + Destiny::HERO_HANDLE)
			? ToString(Main_Data::game_player->GetSpriteName())
			: ToString(ch->GetSpriteName());
		if (sprite_name.empty()) return nullptr;
		auto is = FileFinder::OpenImage("CharSet", sprite_name);
		bool loaded = LoadIndexedImage(is, true, sheet);
		if (loaded) sheet.FlushPalette(handle);
		if (!loaded) {
			BitmapRef src = Cache::Charset(sprite_name);
			if (!src) return nullptr;
			sheet.InitFromBitmap(*src, is_indexed, true);
		}
	} else {
		if (auto* pic = Main_Data::game_pictures->GetPicturePtr(handle)) {
			bool transp = pic->data.use_transparent_color;
			bool loaded = false;
			if (!pic->data.name.empty() && pic->data.name != "<AuroraSheet>") {
				auto is = FileFinder::OpenImage("Picture", pic->data.name);
				loaded = LoadIndexedImage(is, transp, sheet);
				if (loaded) sheet.FlushPalette(handle);
			}
			if (!loaded) {
				BitmapRef src;
				if (!pic->data.name.empty() && pic->data.name != "<AuroraSheet>") src = Cache::Picture(pic->data.name, transp);
				else if (pic->sprite && pic->sprite->GetBitmap()) src = pic->sprite->GetBitmap();
				if (src) sheet.InitFromBitmap(*src, is_indexed, transp);
			}
		}
	}

	auto [it, inserted] = _sheets.emplace(handle, std::move(sheet));
	return &it->second;
}

Destiny::AuroraSheet& Game_Destiny::EmplaceSheet(int handle) {
	return _sheets[handle];
}

void Game_Destiny::MarkSheetDirty(int handle) {
	if (handle > 0) {
		_dirty_sheets.insert(handle);
	}
}

void Game_Destiny::FlushDirtySheets() {
	if (_dirty_sheets.empty()) {
		return;
	}
	auto pending = std::move(_dirty_sheets);
	_dirty_sheets.clear();
	for (int handle : pending) {
		if (auto* sheet = GetSheet(handle)) {
			if (sheet->dirty) {
				sheet->FlushPalette(handle);
			}
			ApplySheetToTarget(handle);
		}
	}
}

void Game_Destiny::ApplySheetToTarget(int handle) {
	auto* sheet = GetSheet(handle);
	if (!sheet) {
		return;
	}
	if (sheet->dirty) {
		sheet->FlushPalette(handle);
	}
	if (!sheet->bitmap) {
		return;
	}

	if (handle == Destiny::FACESET_HANDLE) {
		Main_Data::game_system->SetAuroraFaceBitmap(sheet->bitmap);
	} else if (handle >= 10000) {
		if (Game_Character* ch = ResolveCharacterFromHandle(handle)) {
			ch->SetAuroraBitmap(sheet->bitmap);
			RefreshMapDrawing();
		}
	} else if (handle > 0) {
		Main_Data::game_pictures->GetPicture(handle).AttachAuroraSheet(sheet->bitmap);
	}
}

void Game_Destiny::InvalidateSheet(int handle) {
	_dirty_sheets.erase(handle);
	_sheets.erase(handle);
}

void Game_Destiny::RefreshMapDrawing() {
	auto* scene = static_cast<Scene_Map*>(Scene::Find(Scene::Map).get());
	if (scene && scene->spriteset) {
		scene->spriteset->Refresh();
	}
}

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				DestinyScript v2.0 Tokenizer & Execution Engine
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

namespace {
	enum class TokenType {
		Eof,
		Number,
		String,
		InterpString, // <<<TAG$ ... $(expr) ... TAG
		Identifier,

		Semicolon,
		Comma,
		Dot,
		Question,
		Colon,
		OpenParen,
		CloseParen,
		OpenBracket,
		CloseBracket,
		OpenBrace,
		CloseBrace,

		Assign,
		PlusAssign,
		MinusAssign,
		MultiplyAssign,
		DivideAssign,
		ModuloAssign,
		BitAndAssign,
		BitOrAssign,
		BitXorAssign,
		ShiftLeftAssign,
		ShiftRightAssign,
		ConcatAssign,

		Equal,
		NotEqual,
		EqualType,
		NotEqualType,
		Less,
		LessEqual,
		Greater,
		GreaterEqual,

		Plus,
		Minus,
		Multiply,
		Divide,
		Modulo,
		BitAnd,
		BitOr,
		BitXor,
		BitNot,
		ShiftLeft,
		ShiftRight,
		ShiftRightLogical,
		Concat,

		LogicalAnd,
		LogicalOr,
		LogicalNot,
		Increment,
		Decrement,

		KwIf,
		KwElseIf,
		KwElse,
		KwEndIf,
		KwWhile,
		KwEndWhile,
		KwDo,
		KwLoop,
		KwUntil,
		KwFor,
		KwNext,
		KwSwitch,
		KwCase,
		KwDefault,
		KwEndSwitch,
		KwBreak,
		KwContinue,
		KwPause,
		KwExit,
		KwReturn,
		KwVar,
		KwTrue,
		KwFalse,
		KwNull
	};

	struct Token {
		TokenType type = TokenType::Eof;
		Destiny::Value val;
		std::string text;
	};

	std::unordered_map<std::string, std::vector<Token>>& GetTokenCache() {
		static std::unordered_map<std::string, std::vector<Token>> cache;
		return cache;
	}

	class Lexer {
	public:
		explicit Lexer(std::string_view src) : _src(src) {}

		std::vector<Token> Tokenize() {
			std::vector<Token> tokens;
			while (true) {
				Token t = Next();
				tokens.push_back(std::move(t));
				if (tokens.back().type == TokenType::Eof) {
					break;
				}
			}
			return tokens;
		}

		bool HasError() const { return _error_code != 0; }
		int GetErrorCode() const { return _error_code; }

	private:
		std::string_view _src;
		size_t _pos = 0;
		int _error_code = 0;

		static bool IsIdentChar(char c) {
			return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
		}

		void SkipWhitespace() {
			while (_pos < _src.size()) {
				char c = _src[_pos];
				if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0x0B) {
					++_pos;
					continue;
				}
				if ((c == '/' || c == '\\') && _pos + 1 < _src.size()) {
					if (_src[_pos + 1] == c) {
						_pos += 2;
						while (_pos < _src.size() && _src[_pos] != '\n' && _src[_pos] != '\r') {
							++_pos;
						}
						continue;
					}
					if (c == '/' && _src[_pos + 1] == '*') {
						_pos += 2;
						while (_pos + 1 < _src.size() && !(_src[_pos] == '*' && _src[_pos + 1] == '/')) {
							++_pos;
						}
						if (_pos + 1 < _src.size()) {
							_pos += 2;
						} else {
							_pos = _src.size();
						}
						continue;
					}
				}
				break;
			}
		}

		Token Next() {
			SkipWhitespace();
			if (_pos >= _src.size()) {
				return { TokenType::Eof, {}, "" };
			}

			char c = _src[_pos];

			if (std::isdigit(static_cast<unsigned char>(c)) ||
				(c == '.' && _pos + 1 < _src.size() && std::isdigit(static_cast<unsigned char>(_src[_pos + 1])))) {
				return LexNumber();
			}

			if (c == '"') {
				return LexString();
			}

			if (c == '<' && _pos + 2 < _src.size() && _src[_pos + 1] == '<' && _src[_pos + 2] == '<') {
				return LexHereDoc();
			}

			if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
				return LexIdentifier();
			}

			return LexOperator();
		}

		Token LexNumber() {
			size_t start = _pos;
			if (_src[_pos] == '0' && _pos + 1 < _src.size()) {
				char next = static_cast<char>(std::tolower(static_cast<unsigned char>(_src[_pos + 1])));
				if (next == 'x' || next == 'b' || next == 'o') {
					int base = (next == 'x') ? 16 : (next == 'b') ? 2 : 8;
					_pos += 2;
					size_t digits_start = _pos;
					while (_pos < _src.size()) {
						char ch = _src[_pos];
						bool valid = (base == 16 && std::isxdigit(static_cast<unsigned char>(ch)))
							|| (base == 2 && (ch == '0' || ch == '1'))
							|| (base == 8 && ch >= '0' && ch <= '7');
						if (!valid) {
							break;
						}
						++_pos;
					}
					if (_pos == digits_start || (_pos < _src.size() && (_src[_pos] == '.' || std::isalnum(static_cast<unsigned char>(_src[_pos]))))) {
						_error_code = Destiny::ERROR_SYNTAX;
						return { TokenType::Number, Destiny::Value(0), std::string(_src.substr(start, _pos - start)) };
					}
					std::string digits(_src.substr(digits_start, _pos - digits_start));
					int64_t v = std::strtoll(digits.c_str(), nullptr, base);
					return { TokenType::Number, Destiny::Value(v), std::string(_src.substr(start, _pos - start)) };
				}
			}

			bool is_float = false;
			int sig_digits = 0;
			while (_pos < _src.size()) {
				char ch = _src[_pos];
				if (std::isdigit(static_cast<unsigned char>(ch))) {
					++sig_digits;
					++_pos;
				} else if (ch == '.' && !is_float) {
					if (_pos + 1 < _src.size() && std::isdigit(static_cast<unsigned char>(_src[_pos + 1]))) {
						is_float = true;
						++_pos;
					} else {
						break;
					}
				} else {
					break;
				}
			}

			std::string num_str(_src.substr(start, _pos - start));
			if (is_float) {
				if (sig_digits > 18) {
					_error_code = Destiny::ERROR_FLOATLENGTH;
				}
				return { TokenType::Number, Destiny::Value(std::strtod(num_str.c_str(), nullptr)), num_str };
			}
			// Match GetNumber in Interpret.asm: int32 overflow promotes to double
			long long val = std::strtoll(num_str.c_str(), nullptr, 10);
			if (val > 2147483647LL || val < -2147483648LL) {
				return { TokenType::Number, Destiny::Value(std::strtod(num_str.c_str(), nullptr)), num_str };
			}
			return { TokenType::Number, Destiny::Value(static_cast<int64_t>(val)), num_str };
		}

		Token LexString() {
			std::string str;
			bool closed = false;
			while (_pos < _src.size() && _src[_pos] == '"') {
				++_pos;
				closed = false;
				while (_pos < _src.size()) {
					if (_src[_pos] == '"') {
						++_pos;
						closed = true;
						if (_pos < _src.size() && _src[_pos] == '"') {
							str += '"';
						}
						break;
					}
					str += _src[_pos++];
				}
				if (!closed) {
					_error_code = Destiny::ERROR_SYNTAX;
					break;
				}
			}
			return { TokenType::String, Destiny::Value(std::move(str)), "" };
		}

		Token LexHereDoc() {
			_pos += 3;
			size_t tag_start = _pos;
			while (_pos < _src.size() && IsIdentChar(_src[_pos])) {
				++_pos;
			}
			std::string tag(_src.substr(tag_start, _pos - tag_start));
			if (tag.empty()) {
				_error_code = Destiny::ERROR_SYNTAX;
				return { TokenType::String, Destiny::Value(""), "" };
			}

			bool is_complex = false;
			if (_pos < _src.size() && _src[_pos] == '$') {
				is_complex = true;
				++_pos;
			}

			while (_pos < _src.size() && (_src[_pos] == ' ' || _src[_pos] == '\t' || _src[_pos] == '\r' || _src[_pos] == 0x0B)) {
				++_pos;
			}
			if (_pos < _src.size() && _src[_pos] == '\n') {
				++_pos;
			} else {
				_error_code = Destiny::ERROR_SYNTAX;
				return { TokenType::String, Destiny::Value(""), "" };
			}

			size_t content_start = _pos;
			size_t scan = _pos;
			while (scan < _src.size()) {
				if (_src[scan] == '\n') {
					size_t line_start = scan + 1;
					if (line_start + tag.size() <= _src.size() &&
						_src.substr(line_start, tag.size()) == tag) {
						size_t after_tag = line_start + tag.size();
						if (after_tag == _src.size() || !IsIdentChar(_src[after_tag])) {
							size_t content_end = scan;
							if (content_end > content_start && _src[content_end - 1] == '\r') {
								--content_end;
							}
							std::string content(_src.substr(content_start, content_end - content_start));
							_pos = after_tag;
							return {
								is_complex ? TokenType::InterpString : TokenType::String,
								Destiny::Value(std::move(content)),
								""
							};
						}
					}
				}
				++scan;
			}

			_error_code = Destiny::ERROR_SYNTAX;
			_pos = _src.size();
			return { TokenType::String, Destiny::Value(""), "" };
		}

		Token LexIdentifier() {
			size_t start = _pos;
			while (_pos < _src.size() && IsIdentChar(_src[_pos])) {
				++_pos;
			}
			std::string id(_src.substr(start, _pos - start));
			std::string lower_id = Utils::LowerCase(id);

			if (lower_id == "if") return { TokenType::KwIf, {}, lower_id };
			if (lower_id == "elseif") return { TokenType::KwElseIf, {}, lower_id };
			if (lower_id == "else") return { TokenType::KwElse, {}, lower_id };
			if (lower_id == "endif") return { TokenType::KwEndIf, {}, lower_id };
			if (lower_id == "while") return { TokenType::KwWhile, {}, lower_id };
			if (lower_id == "endwhile") return { TokenType::KwEndWhile, {}, lower_id };
			if (lower_id == "do") return { TokenType::KwDo, {}, lower_id };
			if (lower_id == "loop") return { TokenType::KwLoop, {}, lower_id };
			if (lower_id == "until") return { TokenType::KwUntil, {}, lower_id };
			if (lower_id == "for") return { TokenType::KwFor, {}, lower_id };
			if (lower_id == "next") return { TokenType::KwNext, {}, lower_id };
			if (lower_id == "switch") return { TokenType::KwSwitch, {}, lower_id };
			if (lower_id == "case") return { TokenType::KwCase, {}, lower_id };
			if (lower_id == "default") return { TokenType::KwDefault, {}, lower_id };
			if (lower_id == "endswitch") return { TokenType::KwEndSwitch, {}, lower_id };
			if (lower_id == "break") return { TokenType::KwBreak, {}, lower_id };
			if (lower_id == "continue") return { TokenType::KwContinue, {}, lower_id };
			if (lower_id == "pause") return { TokenType::KwPause, {}, lower_id };
			if (lower_id == "exit") return { TokenType::KwExit, {}, lower_id };
			if (lower_id == "return") return { TokenType::KwReturn, {}, lower_id };
			if (lower_id == "var") return { TokenType::KwVar, {}, lower_id };
			if (lower_id == "true") return { TokenType::KwTrue, Destiny::Value(true), lower_id };
			if (lower_id == "false") return { TokenType::KwFalse, Destiny::Value(false), lower_id };
			if (lower_id == "null") return { TokenType::KwNull, Destiny::Value(), lower_id };

			return { TokenType::Identifier, {}, lower_id };
		}

		Token LexOperator() {
			char c = _src[_pos++];
			auto match = [&](char expected) -> bool {
				if (_pos < _src.size() && _src[_pos] == expected) {
					++_pos;
					return true;
				}
				return false;
			};

			switch (c) {
				case ';': return { TokenType::Semicolon, {}, ";" };
				case ',': return { TokenType::Comma, {}, "," };
				case '?': return { TokenType::Question, {}, "?" };
				case ':': return { TokenType::Colon, {}, ":" };
				case '(': return { TokenType::OpenParen, {}, "(" };
				case ')': return { TokenType::CloseParen, {}, ")" };
				case '[': return { TokenType::OpenBracket, {}, "[" };
				case ']': return { TokenType::CloseBracket, {}, "]" };
				case '{': return { TokenType::OpenBrace, {}, "{" };
				case '}': return { TokenType::CloseBrace, {}, "}" };
				case '~': return { TokenType::BitNot, {}, "~" };

				case '.':
					if (match('.')) {
						if (match('=')) return { TokenType::ConcatAssign, {}, "..=" };
						return { TokenType::Concat, {}, ".." };
					}
					return { TokenType::Dot, {}, "." };

				case '+':
					if (match('+')) return { TokenType::Increment, {}, "++" };
					if (match('=')) return { TokenType::PlusAssign, {}, "+=" };
					return { TokenType::Plus, {}, "+" };
				case '-':
					if (match('-')) return { TokenType::Decrement, {}, "--" };
					if (match('=')) return { TokenType::MinusAssign, {}, "-=" };
					return { TokenType::Minus, {}, "-" };
				case '*':
					if (match('=')) return { TokenType::MultiplyAssign, {}, "*=" };
					return { TokenType::Multiply, {}, "*" };
				case '/':
					if (match('=')) return { TokenType::DivideAssign, {}, "/=" };
					return { TokenType::Divide, {}, "/" };
				case '%':
					if (match('=')) return { TokenType::ModuloAssign, {}, "%=" };
					return { TokenType::Modulo, {}, "%" };
				case '^':
					if (match('=')) return { TokenType::BitXorAssign, {}, "^=" };
					return { TokenType::BitXor, {}, "^" };
				case '&':
					if (match('&')) return { TokenType::LogicalAnd, {}, "&&" };
					if (match('=')) return { TokenType::BitAndAssign, {}, "&=" };
					return { TokenType::BitAnd, {}, "&" };
				case '|':
					if (match('|')) return { TokenType::LogicalOr, {}, "||" };
					if (match('=')) return { TokenType::BitOrAssign, {}, "|=" };
					return { TokenType::BitOr, {}, "|" };
				case '=':
					if (match('=')) {
						if (match('=')) return { TokenType::EqualType, {}, "===" };
						return { TokenType::Equal, {}, "==" };
					}
					if (match('<')) return { TokenType::LessEqual, {}, "=<" };
					if (match('>')) return { TokenType::GreaterEqual, {}, "=>" };
					return { TokenType::Assign, {}, "=" };
				case '!':
					if (match('=')) {
						if (match('=')) return { TokenType::NotEqualType, {}, "!==" };
						return { TokenType::NotEqual, {}, "!=" };
					}
					return { TokenType::LogicalNot, {}, "!" };
				case '<':
					if (match('<')) {
						if (match('=')) return { TokenType::ShiftLeftAssign, {}, "<<=" };
						return { TokenType::ShiftLeft, {}, "<<" };
					}
					if (match('=')) return { TokenType::LessEqual, {}, "<=" };
					if (match('>')) return { TokenType::NotEqual, {}, "<>" };
					return { TokenType::Less, {}, "<" };
				case '>':
					if (match('>')) {
						if (match('>')) return { TokenType::ShiftRightLogical, {}, ">>>" };
						if (match('=')) return { TokenType::ShiftRightAssign, {}, ">>=" };
						return { TokenType::ShiftRight, {}, ">>" };
					}
					if (match('=')) return { TokenType::GreaterEqual, {}, ">=" };
					return { TokenType::Greater, {}, ">" };
				default:
					_error_code = Destiny::ERROR_SYNTAX;
					return { TokenType::Eof, {}, "" };
			}
		}
	};

	enum class ExecFlow {
		Normal,
		Break,
		Continue,
		Return,
		Exit,
		Pause
	};

	class InterpreterContext {
	public:
		InterpreterContext(
			const std::vector<Token>& tokens,
			Game_Destiny& host,
			std::unordered_map<std::string, Destiny::Value>& vars,
			int calling_event_id,
			int script_key = 0
		) : _tokens(tokens), _host(host), _vars(vars), _calling_event_id(calling_event_id), _script_key(script_key) {}

		bool Run() {
			if (auto* paused = _host.GetPausedScript(_script_key)) {
				_pc = paused->pc;
				_open_breaks = paused->open_breaks;
				_open_continues = paused->open_continues;
				auto frames = std::move(paused->frames);
				if (!paused->local_vars.empty()) {
					for (auto& kv : paused->local_vars) {
						_vars[kv.first] = std::move(kv.second);
					}
				}
				_host.ClearPausedScript(_script_key);

				if (!frames.empty()) {
					ResumeFrames(frames, 0);
				}
			}

			while (_flow == ExecFlow::Normal && !_host.IsHalted() &&
				   _pc < _tokens.size() && _tokens[_pc].type != TokenType::Eof) {
				ExecuteStatement();
				if (_host.IsHalted()) {
					return true;
				}
				if (_flow == ExecFlow::Exit || _flow == ExecFlow::Return) {
					_host.FlushDirtySheets();
					return true;
				}
				if (_flow == ExecFlow::Pause) {
					break;
				}
				if (_flow != ExecFlow::Normal) {
					_flow = ExecFlow::Normal;
				}
			}

			if (!_host.IsHalted()) {
				_host.FlushDirtySheets();
			}

			if (_flow == ExecFlow::Pause) {
				std::reverse(_unwind_frames.begin(), _unwind_frames.end());
				Destiny::PausedScriptState state;
				state.pc = _pc;
				state.open_breaks = _open_breaks;
				state.open_continues = _open_continues;
				state.wait_frames = _pending_wait_frames;
				state.frames = std::move(_unwind_frames);
				if (!_vars.empty()) {
					state.local_vars = _vars;
				}
				_host.SetPausedScript(_script_key, std::move(state));
				return false;
			}
			return true;
		}

		Destiny::Value RunExpression() {
			if (_pc < _tokens.size() && _tokens[_pc].type != TokenType::Eof) {
				return EvaluateExpression();
			}
			return Destiny::Value();
		}

	private:
		const std::vector<Token>& _tokens;
		Game_Destiny& _host;
		std::unordered_map<std::string, Destiny::Value>& _vars;
		int _calling_event_id = 0;
		size_t _pc = 0;
		ExecFlow _flow = ExecFlow::Normal;
		int _loop_op_level = 1;
		int _open_breaks = 0;
		int _open_continues = 0;
		int _step_count = 0;
		int _last_int_bytes = 4;
		bool _last_primary_was_this = false;
		int _script_key = 0;
		int _pending_wait_frames = 0;
		std::vector<Destiny::PausedControlFrame> _unwind_frames;
		static constexpr int MAX_STEPS = 5000000;

		struct LValue {
			enum class ObjKind : uint8_t {
				None,
				Picture,
				AuroraSheet,
				AuroraPixel,
				AuroraPalette
			};

			enum class Kind {
				None,
				ReadOnly,
				Variable,
				RmVariable,
				RmSwitch,
				Dword,
				Float,
				String,
				AuroraPalette,
				AuroraPixel,
				AuroraTransparent,
				PictureProp,
				EventProp,
				ActorProp,
				FacesetProp,
				PanoramaProp,
				ScreenProp,
				MapProp,
				MouseProp,
				MapTile,
				DestinyLanguage,
				ErrorEnabled,
				ConvertDecimalComma
			};
			Kind kind = Kind::None;
			ObjKind obj_kind = ObjKind::None;
			std::string name;
			std::string prop_name;
			int index = 0;
			int index2 = 0;
			int handle = 0;
		};

		const Token& Peek(size_t offset = 0) const {
			size_t idx = _pc + offset;
			if (idx >= _tokens.size()) {
				return _tokens.back();
			}
			return _tokens[idx];
		}

		const Token& Advance() {
			if (_pc < _tokens.size()) {
				return _tokens[_pc++];
			}
			return _tokens.back();
		}

		bool Match(TokenType type) {
			if (Peek().type == type) {
				Advance();
				return true;
			}
			return false;
		}

		bool ShouldAbort() const {
			return _flow != ExecFlow::Normal || _host.IsHalted() || _pc >= _tokens.size();
		}

		void ResumeFrames(const std::vector<Destiny::PausedControlFrame>& frames, size_t depth) {
			const auto& f = frames[depth];
			bool has_child = (depth + 1 < frames.size());

			auto run_body_step = [&](auto&& at_end) {
				if (has_child) {
					ResumeFrames(frames, depth + 1);
				}
				while (_flow == ExecFlow::Normal && !_host.IsHalted() &&
					   _pc < _tokens.size() && Peek().type != TokenType::Eof && !at_end()) {
					ExecuteStatement();
					if (ShouldAbort()) {
						break;
					}
				}
			};

			switch (f.kind) {
				case Destiny::PausedControlFrame::Kind::If: {
					run_body_step([&]() {
						TokenType t = Peek().type;
						if (f.is_braced) {
							return t == TokenType::CloseBrace;
						}
						if (f.in_else) {
							return t == TokenType::KwEndIf;
						}
						return t == TokenType::KwEndIf || t == TokenType::KwElse || t == TokenType::KwElseIf;
					});
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back(f);
						return;
					}
					if (_flow != ExecFlow::Normal || _host.IsHalted()) {
						SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwEndIf);
						return;
					}
					if (f.is_braced) {
						Match(TokenType::CloseBrace);
						if (!f.in_else) {
							SkipTrailingBracedElse();
						}
					} else if (!f.in_else && (Match(TokenType::KwElseIf) || Match(TokenType::KwElse))) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else if (Match(TokenType::KwEndIf)) {
						Match(TokenType::Semicolon);
					}
					break;
				}
				case Destiny::PausedControlFrame::Kind::For: {
					run_body_step([&]() {
						return Peek().type == (f.is_braced ? TokenType::CloseBrace : TokenType::KwNext);
					});
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back(f);
						return;
					}
					if (_flow == ExecFlow::Break) {
						if (--_loop_op_level <= 0) {
							_flow = ExecFlow::Normal;
						}
						--_open_breaks;
						--_open_continues;
						_pc = f.body_start_pc;
						SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwNext);
						return;
					}
					if (_flow == ExecFlow::Continue) {
						if (--_loop_op_level > 0) {
							--_open_breaks;
							--_open_continues;
							return;
						}
						_flow = ExecFlow::Normal;
					} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
						--_open_breaks;
						--_open_continues;
						return;
					}
					_pc = f.step_pc;
					if (Peek().type != TokenType::CloseParen) {
						EvaluateExpression();
					}
					ContinueForLoop(f.cond_pc, f.step_pc, f.body_start_pc, f.is_braced);
					break;
				}
				case Destiny::PausedControlFrame::Kind::While: {
					run_body_step([&]() {
						TokenType t = Peek().type;
						return f.is_braced ? (t == TokenType::CloseBrace) : (t == TokenType::KwEndWhile || t == TokenType::KwLoop);
					});
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back(f);
						return;
					}
					if (_flow == ExecFlow::Break) {
						if (--_loop_op_level <= 0) {
							_flow = ExecFlow::Normal;
						}
						--_open_breaks;
						--_open_continues;
						_pc = f.body_start_pc;
						SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwEndWhile, TokenType::KwLoop);
						return;
					}
					if (_flow == ExecFlow::Continue) {
						if (--_loop_op_level > 0) {
							--_open_breaks;
							--_open_continues;
							return;
						}
						_flow = ExecFlow::Normal;
					} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
						--_open_breaks;
						--_open_continues;
						return;
					}
					ContinueWhileLoop(f.cond_pc, f.body_start_pc, f.is_braced);
					break;
				}
				case Destiny::PausedControlFrame::Kind::Do: {
					run_body_step([&]() {
						TokenType t = Peek().type;
						if (f.is_braced) {
							return t == TokenType::CloseBrace;
						}
						return f.is_head_do ? (t == TokenType::KwLoop)
							: (t == TokenType::KwWhile || t == TokenType::KwUntil || t == TokenType::KwLoop);
					});
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back(f);
						return;
					}
					if (_flow == ExecFlow::Break) {
						if (--_loop_op_level <= 0) {
							_flow = ExecFlow::Normal;
						}
						--_open_breaks;
						--_open_continues;
						_pc = f.body_start_pc;
						SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwDo);
						if (f.is_braced) {
							SkipDoTailCondition();
						}
						return;
					}
					if (_flow == ExecFlow::Continue) {
						if (--_loop_op_level > 0) {
							--_open_breaks;
							--_open_continues;
							return;
						}
						_flow = ExecFlow::Normal;
						if (!f.is_braced) {
							while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
								   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop &&
								   Peek().type != TokenType::Eof) {
								Advance();
							}
						}
					} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
						--_open_breaks;
						--_open_continues;
						return;
					}
					if (f.is_head_do) {
						ContinueDoHeadLoop(f.cond_pc, f.body_start_pc, f.is_until);
					} else {
						if (f.is_braced) {
							Match(TokenType::CloseBrace);
						}
						bool has_loop = Match(TokenType::KwLoop);
						bool is_until = Match(TokenType::KwUntil);
						bool is_while = !is_until && Match(TokenType::KwWhile);
						if (!is_until && !is_while) {
							if (has_loop) {
								Match(TokenType::Semicolon);
								ContinueDoTailLoop(f.body_start_pc, f.is_braced);
							} else {
								_host.RecordError(Destiny::ERROR_MISSINGCONDITION);
								--_open_breaks;
								--_open_continues;
							}
							return;
						}
						if (!Match(TokenType::OpenParen)) {
							_host.RecordError(Destiny::ERROR_SYNTAX);
							--_open_breaks;
							--_open_continues;
							return;
						}
						Destiny::Value cond = EvaluateExpression();
						Match(TokenType::CloseParen);
						Match(TokenType::Semicolon);
						if (is_until ? !cond.ToBool() : cond.ToBool()) {
							ContinueDoTailLoop(f.body_start_pc, f.is_braced);
						} else {
							--_open_breaks;
							--_open_continues;
						}
					}
					break;
				}
				case Destiny::PausedControlFrame::Kind::Switch: {
					if (has_child) {
						ResumeFrames(frames, depth + 1);
					}
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back(f);
						return;
					}
					if (_flow == ExecFlow::Break) {
						if (--_loop_op_level <= 0) {
							_flow = ExecFlow::Normal;
						}
						SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwEndSwitch);
						--_open_breaks;
						--_open_continues;
						return;
					}
					if (_flow == ExecFlow::Continue) {
						if (_loop_op_level == 1) {
							_host.RecordError(Destiny::ERROR_CONTINUEDOESNTPOINTTOLOOP);
							_flow = ExecFlow::Normal;
						} else {
							--_loop_op_level;
							SkipUntilBlockEnd(f.is_braced ? TokenType::CloseBrace : TokenType::KwEndSwitch);
						}
						--_open_breaks;
						--_open_continues;
						return;
					}
					if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
						--_open_breaks;
						--_open_continues;
						return;
					}
					RunSwitchBody(f.is_braced);
					if (_flow == ExecFlow::Pause) {
						return;
					}
					--_open_breaks;
					--_open_continues;
					break;
				}
			}
		}

		void CheckLimits() {
			if (++_step_count > MAX_STEPS) {
				_flow = ExecFlow::Exit;
				_pc = _tokens.size();
				Output::Warning("[Destiny]: Script exceeded maximum execution steps limit");
			}
		}

		int ResolveThisEventId() const {
			if (_calling_event_id > 0) {
				return _calling_event_id;
			}
			int id = Game_Interpreter::GetForegroundInterpreter().GetThisEventId();
			return id > 0 ? id : Destiny::HERO_HANDLE;
		}

		int ResolveSpecialEventId(int id, bool was_this) const {
			if (was_this || id == Destiny::THIS_HANDLE) {
				return ResolveThisEventId();
			}
			return id;
		}

		static int ParseSmallInt(std::string_view sv) {
			int val = 0;
			for (char c : sv) {
				if (c < '0' || c > '9') break;
				val = val * 10 + (c - '0');
			}
			return val;
		}

		int ResolveAuroraHandle(std::string_view obj) const {
			if (obj.size() >= 6 && obj.compare(obj.size() - 6, 6, ".pixel") == 0) {
				obj.remove_suffix(6);
			}
			if (obj.size() >= 8 && obj.compare(obj.size() - 8, 8, ".palette") == 0) {
				obj.remove_suffix(8);
			}
			if (obj.size() >= 12 && obj.compare(obj.size() - 12, 12, ".aurorasheet") == 0) {
				obj.remove_suffix(12);
			}

			if (obj == "faceset") {
				return Destiny::FACESET_HANDLE;
			}
			if (obj.size() > 6 && obj.compare(0, 6, "event_") == 0) {
				int id = ParseSmallInt(obj.substr(6));
				if (id == 0) {
					id = ResolveThisEventId();
				}
				return 10000 + id;
			}
			if (obj.size() > 8 && obj.compare(0, 8, "picture_") == 0) {
				return ParseSmallInt(obj.substr(8));
			}
			return 0;
		}

		static bool IsAuroraTargetObject(const std::string& obj) {
			if (EndsWith(obj, ".aurorasheet")) {
				return true;
			}
			if (obj.rfind("picture_", 0) == 0 && obj.find('.') == std::string::npos) {
				return true;
			}
			return false;
		}

		std::string InterpolateHereDoc(std::string_view raw) {
			std::string out;
			out.reserve(raw.size());
			size_t i = 0;
			while (i < raw.size()) {
				if (raw[i] == '$' && i + 1 < raw.size() && raw[i + 1] == '(') {
					size_t p = i + 2;
					int depth = 1;
					bool in_str = false;
					while (p < raw.size() && depth > 0) {
						char ch = raw[p];
						if (ch == '"') {
							if (in_str && p + 1 < raw.size() && raw[p + 1] == '"') {
								p += 2;
								continue;
							}
							in_str = !in_str;
						} else if (!in_str) {
							if (ch == '(') ++depth;
							else if (ch == ')') --depth;
						}
						++p;
					}
					if (depth == 0) {
						std::string_view expr = raw.substr(i + 2, p - (i + 2) - 1);
						out += _host.EvaluateExpression(expr, _calling_event_id).ToString();
						i = p;
						continue;
					}
				}
				out += raw[i++];
			}
			return out;
		}

		int ParseLoopOpLevel() {
			int level = 1;
			if (Match(TokenType::OpenParen)) {
				Destiny::Value v = EvaluateExpression();
				level = static_cast<int>(v.ToInt());
				if (!Match(TokenType::CloseParen)) {
					_host.RecordError(Destiny::ERROR_SYNTAX);
				}
			}
			return level;
		}

		void SkipExpressionTokens(TokenType stop_token) {
			int paren_depth = 0;
			int bracket_depth = 0;
			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (paren_depth == 0 && bracket_depth == 0 && t == stop_token) {
					return;
				}
				if (t == TokenType::OpenParen) {
					++paren_depth;
				} else if (t == TokenType::CloseParen && paren_depth > 0) {
					--paren_depth;
				} else if (t == TokenType::OpenBracket) {
					++bracket_depth;
				} else if (t == TokenType::CloseBracket && bracket_depth > 0) {
					--bracket_depth;
				}
				Advance();
			}
		}

		void SkipUntilBlockEnd(TokenType end_token1, TokenType end_token2 = TokenType::Eof) {
			if (end_token1 == TokenType::CloseBrace) {
				int brace_depth = 1;
				while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
					TokenType t = Peek().type;
					if (t == TokenType::OpenBrace) {
						++brace_depth;
					} else if (t == TokenType::CloseBrace) {
						if (--brace_depth == 0) {
							Advance();
							return;
						}
					}
					Advance();
				}
				return;
			}

			std::vector<TokenType> stack;
			stack.push_back(end_token1);
			(void)end_token2;

			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;

				if (t == TokenType::KwIf || t == TokenType::KwFor || t == TokenType::KwWhile || t == TokenType::KwSwitch) {
					if (t == TokenType::KwWhile && stack.back() == TokenType::KwDo) {
						stack.pop_back();
						Advance();
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
						if (stack.empty()) {
							Match(TokenType::Semicolon);
							return;
						}
						continue;
					}

					TokenType closer = (t == TokenType::KwIf) ? TokenType::KwEndIf
						: (t == TokenType::KwFor) ? TokenType::KwNext
						: (t == TokenType::KwSwitch) ? TokenType::KwEndSwitch
						: TokenType::KwEndWhile;

					Advance();
					if (Match(TokenType::OpenParen)) {
						SkipExpressionTokens(TokenType::CloseParen);
						Match(TokenType::CloseParen);
					}
					if (Match(TokenType::OpenBrace)) {
						stack.push_back(TokenType::CloseBrace);
					} else {
						stack.push_back(closer);
					}
					continue;
				}

				if (t == TokenType::KwDo) {
					Advance();
					if (Match(TokenType::OpenBrace)) {
						stack.push_back(TokenType::CloseBrace);
					} else {
						stack.push_back(TokenType::KwDo);
					}
					continue;
				}

				if (t == TokenType::OpenBrace) {
					stack.push_back(TokenType::CloseBrace);
					Advance();
					continue;
				}

				TokenType expected = stack.back();
				bool matches = (t == expected)
					|| (expected == TokenType::KwEndWhile && t == TokenType::KwLoop)
					|| (expected == TokenType::KwDo && (t == TokenType::KwLoop || t == TokenType::KwUntil));

				if (matches) {
					stack.pop_back();
					Advance();
					if (t == TokenType::KwUntil) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
					} else if (t == TokenType::KwLoop && (Match(TokenType::KwWhile) || Match(TokenType::KwUntil))) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
					}
					if (stack.empty()) {
						Match(TokenType::Semicolon);
						return;
					}
					continue;
				}

				Advance();
			}
		}

		void ExecuteStatement() {
			CheckLimits();
			if (ShouldAbort()) {
				return;
			}

			if (Match(TokenType::Semicolon)) {
				return;
			}

			if (Peek().type == TokenType::KwEndIf || Peek().type == TokenType::KwNext ||
				Peek().type == TokenType::KwEndWhile || Peek().type == TokenType::KwLoop ||
				Peek().type == TokenType::KwEndSwitch || Peek().type == TokenType::CloseBrace) {
				Advance();
				Match(TokenType::Semicolon);
				return;
			}

			if (Match(TokenType::OpenBrace)) {
				while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
					ExecuteStatement();
					if (ShouldAbort()) {
						break;
					}
				}
				Match(TokenType::CloseBrace);
				return;
			}

			if (Match(TokenType::KwIf)) {
				ExecuteIf();
				return;
			}
			if (Match(TokenType::KwFor)) {
				ExecuteFor();
				return;
			}
			if (Match(TokenType::KwWhile)) {
				ExecuteWhile();
				return;
			}
			if (Match(TokenType::KwDo)) {
				ExecuteDoWhile();
				return;
			}
			if (Match(TokenType::KwSwitch)) {
				ExecuteSwitch();
				return;
			}
			if (Match(TokenType::KwBreak)) {
				int lvl = ParseLoopOpLevel();
				if (_open_breaks <= 0) {
					_host.RecordError(Destiny::ERROR_BREAKNOTALLOWEDHERE);
				} else if (lvl <= 0 || lvl > _open_breaks) {
					_host.RecordError(Destiny::ERROR_INVALIDLOOPOPERATIONLEVEL);
				} else {
					_loop_op_level = lvl;
					_flow = ExecFlow::Break;
				}
				Match(TokenType::Semicolon);
				return;
			}
			if (Match(TokenType::KwContinue)) {
				int lvl = ParseLoopOpLevel();
				if (_open_continues <= 0) {
					_host.RecordError(Destiny::ERROR_CONTINUENOTALLOWEDHERE);
				} else if (lvl <= 0 || lvl > _open_continues) {
					_host.RecordError(Destiny::ERROR_INVALIDLOOPOPERATIONLEVEL);
				} else {
					_loop_op_level = lvl;
					_flow = ExecFlow::Continue;
				}
				Match(TokenType::Semicolon);
				return;
			}
			if (Match(TokenType::KwPause)) {
				Match(TokenType::Semicolon);
				_flow = ExecFlow::Pause;
				return;
			}
			if (Match(TokenType::KwExit)) {
				Match(TokenType::Semicolon);
				_flow = ExecFlow::Exit;
				return;
			}
			if (Match(TokenType::KwReturn)) {
				if (Peek().type != TokenType::Semicolon && Peek().type != TokenType::Eof) {
					EvaluateExpression();
				}
				_flow = ExecFlow::Return;
				Match(TokenType::Semicolon);
				return;
			}
			if (Match(TokenType::KwVar)) {
				const std::string& name = Advance().text;
				Destiny::Value val;
				if (Match(TokenType::Assign)) {
					val = EvaluateExpression();
				}
				_vars[name] = val;
				Match(TokenType::Semicolon);
				return;
			}

			EvaluateExpression();
			Match(TokenType::Semicolon);
		}

		void SkipTrailingBracedElse() {
			while (true) {
				if (Match(TokenType::KwElseIf)) {
					if (Match(TokenType::OpenParen)) {
						SkipExpressionTokens(TokenType::CloseParen);
						Match(TokenType::CloseParen);
					}
					if (Match(TokenType::OpenBrace)) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						SkipUntilBlockEnd(TokenType::KwEndIf);
						break;
					}
				} else if (Match(TokenType::KwElse)) {
					if (Match(TokenType::KwIf)) {
						if (Match(TokenType::OpenParen)) {
							SkipExpressionTokens(TokenType::CloseParen);
							Match(TokenType::CloseParen);
						}
						if (Match(TokenType::OpenBrace)) {
							SkipUntilBlockEnd(TokenType::CloseBrace);
						} else {
							SkipUntilBlockEnd(TokenType::KwEndIf);
							break;
						}
					} else if (Match(TokenType::OpenBrace)) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
						break;
					} else {
						SkipUntilBlockEnd(TokenType::KwEndIf);
						break;
					}
				} else {
					break;
				}
			}
		}

		void SkipDoTailCondition() {
			if (Match(TokenType::KwLoop) || Match(TokenType::KwWhile) || Match(TokenType::KwUntil)) {
				Match(TokenType::KwWhile) || Match(TokenType::KwUntil);
				if (Match(TokenType::OpenParen)) {
					SkipExpressionTokens(TokenType::CloseParen);
					Match(TokenType::CloseParen);
				}
				Match(TokenType::Semicolon);
			}
		}

		void ExecuteIf() {
			if (!Match(TokenType::OpenParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}
			Destiny::Value cond = EvaluateExpression();
			if (!Match(TokenType::CloseParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}

			bool is_braced = Match(TokenType::OpenBrace);

			if (cond.ToBool()) {
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::If, 0, 0, 0, true, false, false, false });
						return;
					}
					if (_flow != ExecFlow::Normal || _host.IsHalted()) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						Match(TokenType::CloseBrace);
					}
					SkipTrailingBracedElse();
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf &&
						   Peek().type != TokenType::KwElse && Peek().type != TokenType::KwElseIf &&
						   Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::If, 0, 0, 0, false, false, false, false });
						return;
					}
					if (_flow != ExecFlow::Normal || _host.IsHalted()) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else if (Match(TokenType::KwElseIf) || Match(TokenType::KwElse)) {
						SkipUntilBlockEnd(TokenType::KwEndIf);
					} else if (Match(TokenType::KwEndIf)) {
						Match(TokenType::Semicolon);
					} else {
						_host.RecordError(Destiny::ERROR_MISSINGENDIF);
					}
				}
			} else {
				if (is_braced) {
					SkipUntilBlockEnd(TokenType::CloseBrace);
					if (Match(TokenType::KwElseIf)) {
						ExecuteIf();
						return;
					}
					if (!Match(TokenType::KwElse)) {
						return;
					}
					if (Match(TokenType::KwIf)) {
						ExecuteIf();
						return;
					}
					if (Match(TokenType::OpenBrace)) {
						while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
							ExecuteStatement();
							if (ShouldAbort()) break;
						}
						if (_flow == ExecFlow::Pause) {
							_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::If, 0, 0, 0, true, true, false, false });
							return;
						}
						if (_flow != ExecFlow::Normal || _host.IsHalted()) {
							SkipUntilBlockEnd(TokenType::CloseBrace);
						} else {
							Match(TokenType::CloseBrace);
						}
					} else {
						while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf && Peek().type != TokenType::Eof) {
							ExecuteStatement();
							if (ShouldAbort()) break;
						}
						if (_flow == ExecFlow::Pause) {
							_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::If, 0, 0, 0, false, true, false, false });
							return;
						}
						if (_flow != ExecFlow::Normal || _host.IsHalted()) {
							SkipUntilBlockEnd(TokenType::KwEndIf);
						} else if (Match(TokenType::KwEndIf)) {
							Match(TokenType::Semicolon);
						} else {
							_host.RecordError(Destiny::ERROR_MISSINGENDIF);
						}
					}
				} else {
					int depth = 1;
					while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
						TokenType t = Peek().type;
						if (t == TokenType::KwIf) {
							Advance();
							if (Match(TokenType::OpenParen)) {
								SkipExpressionTokens(TokenType::CloseParen);
								Match(TokenType::CloseParen);
							}
							if (Match(TokenType::OpenBrace)) {
								SkipUntilBlockEnd(TokenType::CloseBrace);
							} else {
								++depth;
							}
							continue;
						}
						if (t == TokenType::KwElseIf && depth == 1) {
							Advance();
							ExecuteIf();
							return;
						}
						if (t == TokenType::KwElse && depth == 1) {
							Advance();
							while (_pc < _tokens.size() && Peek().type != TokenType::KwEndIf && Peek().type != TokenType::Eof) {
								ExecuteStatement();
								if (ShouldAbort()) break;
							}
							if (_flow == ExecFlow::Pause) {
								_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::If, 0, 0, 0, false, true, false, false });
								return;
							}
							if (_flow != ExecFlow::Normal || _host.IsHalted()) {
								SkipUntilBlockEnd(TokenType::KwEndIf);
							} else if (Match(TokenType::KwEndIf)) {
								Match(TokenType::Semicolon);
							} else {
								_host.RecordError(Destiny::ERROR_MISSINGENDIF);
							}
							return;
						}
						if (t == TokenType::KwEndIf) {
							if (--depth == 0) {
								Advance();
								Match(TokenType::Semicolon);
								return;
							}
						}
						Advance();
					}
					_host.RecordError(Destiny::ERROR_MISSINGENDIF);
				}
			}
		}

		void ContinueForLoop(size_t cond_pc, size_t step_pc, size_t body_start_pc, bool is_braced) {
			while (!_host.IsHalted()) {
				CheckLimits();
				if (_flow == ExecFlow::Exit || _flow == ExecFlow::Return) {
					break;
				}

				_pc = cond_pc;
				bool cond_ok = true;
				if (Peek().type != TokenType::Semicolon) {
					cond_ok = EvaluateExpression().ToBool();
				}
				if (!cond_ok) {
					break;
				}

				_pc = body_start_pc;
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwNext && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
				}

				if (_flow == ExecFlow::Pause) {
					_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::For, cond_pc, step_pc, body_start_pc, is_braced, false, false, false });
					return;
				}
				if (_flow == ExecFlow::Break) {
					if (--_loop_op_level <= 0) {
						_flow = ExecFlow::Normal;
					}
					break;
				}
				if (_flow == ExecFlow::Continue) {
					if (--_loop_op_level > 0) {
						break;
					}
					_flow = ExecFlow::Normal;
				} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
					break;
				}

				_pc = step_pc;
				if (Peek().type != TokenType::CloseParen) {
					EvaluateExpression();
				}
			}

			--_open_breaks;
			--_open_continues;

			if (_flow == ExecFlow::Normal && !_host.IsHalted()) {
				_pc = body_start_pc;
				SkipUntilBlockEnd(is_braced ? TokenType::CloseBrace : TokenType::KwNext);
			}
		}

		void ExecuteFor() {
			if (!Match(TokenType::OpenParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}
			if (Peek().type != TokenType::Semicolon) {
				if (Match(TokenType::KwVar)) {
					const std::string& name = Advance().text;
					Destiny::Value val;
					if (Match(TokenType::Assign)) {
						val = EvaluateExpression();
					}
					_vars[name] = val;
				} else {
					EvaluateExpression();
				}
			}
			Match(TokenType::Semicolon);

			size_t cond_pc = _pc;
			SkipExpressionTokens(TokenType::Semicolon);
			Match(TokenType::Semicolon);

			size_t step_pc = _pc;
			if (Peek().type != TokenType::CloseParen) {
				SkipExpressionTokens(TokenType::CloseParen);
			}
			Match(TokenType::CloseParen);

			bool is_braced = Match(TokenType::OpenBrace);
			size_t body_start_pc = _pc;

			++_open_breaks;
			++_open_continues;
			ContinueForLoop(cond_pc, step_pc, body_start_pc, is_braced);
		}

		void ContinueWhileLoop(size_t cond_pc, size_t body_start_pc, bool is_braced) {
			while (!_host.IsHalted()) {
				CheckLimits();
				if (_flow == ExecFlow::Exit || _flow == ExecFlow::Return) {
					break;
				}

				_pc = cond_pc;
				if (!EvaluateExpression().ToBool()) {
					break;
				}

				_pc = body_start_pc;
				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwEndWhile &&
						   Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
				}

				if (_flow == ExecFlow::Pause) {
					_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::While, cond_pc, 0, body_start_pc, is_braced, false, false, false });
					return;
				}
				if (_flow == ExecFlow::Break) {
					if (--_loop_op_level <= 0) {
						_flow = ExecFlow::Normal;
					}
					break;
				}
				if (_flow == ExecFlow::Continue) {
					if (--_loop_op_level > 0) {
						break;
					}
					_flow = ExecFlow::Normal;
				} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
					break;
				}
			}

			--_open_breaks;
			--_open_continues;

			if (_flow == ExecFlow::Normal && !_host.IsHalted()) {
				_pc = body_start_pc;
				SkipUntilBlockEnd(is_braced ? TokenType::CloseBrace : TokenType::KwEndWhile, TokenType::KwLoop);
			}
		}

		void ExecuteWhile() {
			if (!Match(TokenType::OpenParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}
			size_t cond_pc = _pc;
			SkipExpressionTokens(TokenType::CloseParen);
			Match(TokenType::CloseParen);

			bool is_braced = Match(TokenType::OpenBrace);
			size_t body_start_pc = _pc;

			++_open_breaks;
			++_open_continues;
			ContinueWhileLoop(cond_pc, body_start_pc, is_braced);
		}

		void ContinueDoHeadLoop(size_t cond_pc, size_t body_start_pc, bool is_until) {
			while (!_host.IsHalted()) {
				CheckLimits();
				if (_flow == ExecFlow::Exit || _flow == ExecFlow::Return) {
					break;
				}
				_pc = cond_pc;
				Destiny::Value cond = EvaluateExpression();
				bool keep = is_until ? !cond.ToBool() : cond.ToBool();
				if (!keep) {
					break;
				}

				_pc = body_start_pc;
				while (_pc < _tokens.size() && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
					ExecuteStatement();
					if (ShouldAbort()) break;
				}

				if (_flow == ExecFlow::Pause) {
					_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::Do, cond_pc, 0, body_start_pc, false, false, is_until, true });
					return;
				}
				if (_flow == ExecFlow::Break) {
					if (--_loop_op_level <= 0) {
						_flow = ExecFlow::Normal;
					}
					break;
				}
				if (_flow == ExecFlow::Continue) {
					if (--_loop_op_level > 0) {
						break;
					}
					_flow = ExecFlow::Normal;
				} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
					break;
				}
			}

			--_open_breaks;
			--_open_continues;

			if (_flow == ExecFlow::Normal && !_host.IsHalted()) {
				_pc = body_start_pc;
				SkipUntilBlockEnd(TokenType::KwDo);
			}
		}

		void ContinueDoTailLoop(size_t body_start_pc, bool is_braced) {
			while (!_host.IsHalted()) {
				CheckLimits();
				_pc = body_start_pc;

				if (is_braced) {
					while (_pc < _tokens.size() && Peek().type != TokenType::CloseBrace && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::Do, 0, 0, body_start_pc, true, false, false, false });
						return;
					}
					if (_flow != ExecFlow::Normal || _host.IsHalted()) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						Match(TokenType::CloseBrace);
					}
				} else {
					while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
						   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
						ExecuteStatement();
						if (ShouldAbort()) break;
					}
					if (_flow == ExecFlow::Pause) {
						_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::Do, 0, 0, body_start_pc, false, false, false, false });
						return;
					}
				}

				if (_flow == ExecFlow::Break) {
					if (--_loop_op_level <= 0) {
						_flow = ExecFlow::Normal;
					}
					if (!is_braced) {
						while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
							   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
							Advance();
						}
					}
					SkipDoTailCondition();
					break;
				}
				if (_flow == ExecFlow::Continue) {
					if (--_loop_op_level > 0) {
						break;
					}
					_flow = ExecFlow::Normal;
					if (!is_braced) {
						while (_pc < _tokens.size() && Peek().type != TokenType::KwWhile &&
							   Peek().type != TokenType::KwUntil && Peek().type != TokenType::KwLoop && Peek().type != TokenType::Eof) {
							Advance();
						}
					}
				} else if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
					break;
				}

				bool has_loop = Match(TokenType::KwLoop);
				bool is_until = Match(TokenType::KwUntil);
				bool is_while = !is_until && Match(TokenType::KwWhile);
				if (!is_until && !is_while) {
					if (has_loop) {
						Match(TokenType::Semicolon);
						continue;
					}
					_host.RecordError(Destiny::ERROR_MISSINGCONDITION);
					break;
				}

				if (!Match(TokenType::OpenParen)) {
					_host.RecordError(Destiny::ERROR_SYNTAX);
					break;
				}
				Destiny::Value cond = EvaluateExpression();
				Match(TokenType::CloseParen);
				Match(TokenType::Semicolon);

				bool keep_running = is_until ? !cond.ToBool() : cond.ToBool();
				if (!keep_running) {
					break;
				}
			}

			--_open_breaks;
			--_open_continues;
		}

		void ExecuteDoWhile() {
			bool is_braced = Match(TokenType::OpenBrace);

			// Head-controlled Do While(...) / Do Until(...)
			if (!is_braced && (Peek().type == TokenType::KwWhile || Peek().type == TokenType::KwUntil)) {
				bool is_until = Match(TokenType::KwUntil);
				if (!is_until) {
					Match(TokenType::KwWhile);
				}
				if (!Match(TokenType::OpenParen)) {
					_host.RecordError(Destiny::ERROR_SYNTAX);
					return;
				}
				size_t cond_pc = _pc;
				SkipExpressionTokens(TokenType::CloseParen);
				Match(TokenType::CloseParen);
				Match(TokenType::Semicolon);
				size_t body_start_pc = _pc;

				++_open_breaks;
				++_open_continues;
				ContinueDoHeadLoop(cond_pc, body_start_pc, is_until);
				return;
			}

			size_t body_start_pc = _pc;
			++_open_breaks;
			++_open_continues;
			ContinueDoTailLoop(body_start_pc, is_braced);
		}

		void RunSwitchBody(bool is_braced) {
			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (t == TokenType::KwEndSwitch || t == TokenType::CloseBrace) {
					Advance();
					Match(TokenType::Semicolon);
					break;
				}
				if (t == TokenType::KwCase) {
					Advance();
					SkipExpressionTokens(TokenType::Colon);
					Match(TokenType::Colon);
					continue;
				}
				if (t == TokenType::KwDefault) {
					Advance();
					Match(TokenType::Colon);
					continue;
				}
				ExecuteStatement();
				if (_flow == ExecFlow::Pause) {
					_unwind_frames.push_back({ Destiny::PausedControlFrame::Kind::Switch, 0, 0, 0, is_braced, false, false, false });
					return;
				}
				if (_flow == ExecFlow::Break) {
					if (--_loop_op_level <= 0) {
						_flow = ExecFlow::Normal;
					}
					SkipUntilBlockEnd(is_braced ? TokenType::CloseBrace : TokenType::KwEndSwitch);
					break;
				}
				if (_flow == ExecFlow::Continue) {
					if (_loop_op_level == 1) {
						_host.RecordError(Destiny::ERROR_CONTINUEDOESNTPOINTTOLOOP);
						_flow = ExecFlow::Normal;
					} else {
						--_loop_op_level;
						SkipUntilBlockEnd(is_braced ? TokenType::CloseBrace : TokenType::KwEndSwitch);
					}
					break;
				}
				if (_flow == ExecFlow::Return || _flow == ExecFlow::Exit || _host.IsHalted()) {
					break;
				}
			}
		}

		void ExecuteSwitch() {
			if (!Match(TokenType::OpenParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}
			Destiny::Value target = EvaluateExpression();
			if (!Match(TokenType::CloseParen)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return;
			}
			bool is_braced = Match(TokenType::OpenBrace);

			++_open_breaks;
			++_open_continues;

			bool matched = false;
			bool found_any_case = false;
			size_t default_pc = _tokens.size();

			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (t == TokenType::KwEndSwitch || t == TokenType::CloseBrace) {
					Advance();
					Match(TokenType::Semicolon);
					break;
				}
				if (t == TokenType::KwCase) {
					found_any_case = true;
					Advance();
					Destiny::Value case_val = EvaluateExpression();
					if (!Match(TokenType::Colon)) {
						_host.RecordError(Destiny::ERROR_SYNTAX);
						break;
					}
					if (!AreValuesComparable(target, case_val)) {
						_host.RecordError(Destiny::ERROR_NOTCOMPARABLE);
						break;
					}
					bool eq = target.IsString()
						? (target.ToString() == case_val.ToString())
						: target.IsBool()
							? (target.ToBool() == case_val.ToBool())
							: (target.ToFloat() == case_val.ToFloat());
					if (eq) {
						matched = true;
						break;
					}
					continue;
				}
				if (t == TokenType::KwDefault) {
					found_any_case = true;
					Advance();
					if (!Match(TokenType::Colon)) {
						_host.RecordError(Destiny::ERROR_SYNTAX);
						break;
					}
					default_pc = _pc;
					break;
				}
				if (t == TokenType::KwIf || t == TokenType::KwFor || t == TokenType::KwWhile || t == TokenType::KwSwitch || t == TokenType::KwDo) {
					TokenType kw = Advance().type;
					if (Match(TokenType::OpenParen)) {
						SkipExpressionTokens(TokenType::CloseParen);
						Match(TokenType::CloseParen);
					}
					if (Match(TokenType::OpenBrace)) {
						SkipUntilBlockEnd(TokenType::CloseBrace);
					} else {
						TokenType closer = (kw == TokenType::KwIf) ? TokenType::KwEndIf
							: (kw == TokenType::KwFor) ? TokenType::KwNext
							: (kw == TokenType::KwSwitch) ? TokenType::KwEndSwitch
							: (kw == TokenType::KwDo) ? TokenType::KwDo
							: TokenType::KwEndWhile;
						SkipUntilBlockEnd(closer);
					}
				} else {
					Advance();
				}
			}

			if (!found_any_case) {
				_host.RecordError(Destiny::ERROR_MISSINGCASE);
			}

			if (matched || default_pc < _tokens.size()) {
				if (!matched) {
					_pc = default_pc;
				}
				RunSwitchBody(is_braced);
				if (_flow == ExecFlow::Pause) {
					return;
				}
			}

			--_open_breaks;
			--_open_continues;
		}

		// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
		//		Expression Parser (Official ca_bOperatorLevel)
		//		1: ||   2: &&   3: == != <> < <= =< > >= =>
		//		4: ..   5: + -  6: * / %  7: << >> >>> | ^  8: &
		// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

		Destiny::Value EvaluateExpression() {
			_last_int_bytes = 4;
			return ParseAssignment();
		}

		void SkipLogicalRhs(TokenType stop_at_type) {
			int paren = 0, bracket = 0, brace = 0;
			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (paren == 0 && bracket == 0 && brace == 0) {
					if (t == TokenType::Semicolon || t == TokenType::Comma ||
						t == TokenType::CloseParen || t == TokenType::CloseBracket ||
						t == TokenType::CloseBrace || t == TokenType::Question ||
						t == TokenType::Colon || t == TokenType::Assign ||
						t == TokenType::LogicalOr || t == stop_at_type) {
						return;
					}
				}
				if (t == TokenType::OpenParen) ++paren;
				else if (t == TokenType::CloseParen && paren > 0) --paren;
				else if (t == TokenType::OpenBracket) ++bracket;
				else if (t == TokenType::CloseBracket && bracket > 0) --bracket;
				else if (t == TokenType::OpenBrace) ++brace;
				else if (t == TokenType::CloseBrace && brace > 0) --brace;
				Advance();
			}
		}

		void SkipTernaryBranch(TokenType stop_token) {
			int paren = 0, bracket = 0, brace = 0, ternary = 0;
			while (_pc < _tokens.size() && Peek().type != TokenType::Eof) {
				TokenType t = Peek().type;
				if (paren == 0 && bracket == 0 && brace == 0) {
					if (t == TokenType::Question) {
						++ternary;
					} else if (t == TokenType::Colon && ternary > 0) {
						--ternary;
					} else if (ternary == 0 && (t == stop_token || t == TokenType::Semicolon ||
							   t == TokenType::Comma || t == TokenType::CloseParen ||
							   t == TokenType::CloseBracket || t == TokenType::CloseBrace)) {
						return;
					}
				}
				if (t == TokenType::OpenParen) ++paren;
				else if (t == TokenType::CloseParen && paren > 0) --paren;
				else if (t == TokenType::OpenBracket) ++bracket;
				else if (t == TokenType::CloseBracket && bracket > 0) --bracket;
				else if (t == TokenType::OpenBrace) ++brace;
				else if (t == TokenType::CloseBrace && brace > 0) --brace;
				Advance();
			}
		}

		Destiny::Value ParseAssignment() {
			LValue lval;
			Destiny::Value left = ParseTernary(&lval);

			TokenType op = Peek().type;
			if (op == TokenType::Assign || op == TokenType::PlusAssign || op == TokenType::MinusAssign ||
				op == TokenType::MultiplyAssign || op == TokenType::DivideAssign || op == TokenType::ModuloAssign ||
				op == TokenType::BitAndAssign || op == TokenType::BitOrAssign || op == TokenType::BitXorAssign ||
				op == TokenType::ShiftLeftAssign || op == TokenType::ShiftRightAssign || op == TokenType::ConcatAssign) {
				if (lval.kind == LValue::Kind::None || lval.kind == LValue::Kind::ReadOnly) {
					_host.RecordError(Destiny::ERROR_READONLY);
					Advance();
					ParseAssignment();
					return Destiny::Value();
				}
				Advance();
				Destiny::Value right = ParseAssignment();
				if (_host.IsHalted()) {
					return Destiny::Value();
				}

				Destiny::Value result;
				switch (op) {
					case TokenType::Assign:
						result = right;
						break;
					case TokenType::ConcatAssign:
						result = Destiny::Value(left.ToString() + right.ToString());
						break;
					case TokenType::PlusAssign:
						if (left.IsString() || right.IsString()) {
							result = Destiny::Value(left.ToString() + right.ToString());
						} else if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
							result = (left.IsFloat() || right.IsFloat())
								? Destiny::Value(left.ToFloat() + right.ToFloat())
								: Destiny::Value(left.ToInt() + right.ToInt());
						}
						break;
					case TokenType::MinusAssign:
						if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
							result = (left.IsFloat() || right.IsFloat())
								? Destiny::Value(left.ToFloat() - right.ToFloat())
								: Destiny::Value(left.ToInt() - right.ToInt());
						}
						break;
					case TokenType::MultiplyAssign:
						if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
							result = (left.IsFloat() || right.IsFloat())
								? Destiny::Value(left.ToFloat() * right.ToFloat())
								: Destiny::Value(left.ToInt() * right.ToInt());
						}
						break;
					case TokenType::DivideAssign:
						if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
							if (left.IsFloat() || right.IsFloat()) {
								double r = right.ToFloat();
								if (r == 0.0) {
									_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
									result = Destiny::Value(0.0);
								} else {
									result = Destiny::Value(left.ToFloat() / r);
								}
							} else {
								int64_t r = right.ToInt();
								if (r == 0) {
									_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
									result = Destiny::Value(0);
								} else {
									result = Destiny::Value(left.ToInt() / r);
								}
							}
						}
						break;
					case TokenType::ModuloAssign:
						if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
							int64_t r = right.ToInt();
							if (r == 0) {
								_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
								result = Destiny::Value(0);
							} else {
								result = Destiny::Value(left.ToInt() % r);
							}
						}
						break;
					case TokenType::BitAndAssign:
						if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
							result = Destiny::Value(left.ToInt() & right.ToInt());
						}
						break;
					case TokenType::BitOrAssign:
						if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
							result = Destiny::Value(left.ToInt() | right.ToInt());
						}
						break;
					case TokenType::BitXorAssign:
						if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
							result = Destiny::Value(left.ToInt() ^ right.ToInt());
						}
						break;
					case TokenType::ShiftLeftAssign:
						if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
							result = Destiny::Value(left.ToInt() << (right.ToInt() & 31));
						}
						break;
					case TokenType::ShiftRightAssign:
						if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
							result = Destiny::Value(left.ToInt() >> (right.ToInt() & 31));
						}
						break;
					default:
						break;
				}

				if (!_host.IsHalted()) {
					AssignLValue(lval, result);
				}
				return result;
			}

			return left;
		}

		Destiny::Value ParseTernary(LValue* out_lval = nullptr) {
			Destiny::Value cond = ParseLogicalOr(out_lval);
			if (!Match(TokenType::Question)) {
				return cond;
			}
			if (out_lval) {
				*out_lval = LValue();
			}
			if (cond.ToBool()) {
				Destiny::Value then_val = ParseTernary(nullptr);
				if (!Match(TokenType::Colon)) {
					_host.RecordError(Destiny::ERROR_SYNTAX);
					return then_val;
				}
				SkipTernaryBranch(TokenType::Semicolon);
				return then_val;
			}
			SkipTernaryBranch(TokenType::Colon);
			if (!Match(TokenType::Colon)) {
				_host.RecordError(Destiny::ERROR_SYNTAX);
				return Destiny::Value();
			}
			return ParseTernary(nullptr);
		}

		// Level 1: || (short-circuit)
		Destiny::Value ParseLogicalOr(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseLogicalAnd(out_lval);
			while (Match(TokenType::LogicalOr)) {
				if (out_lval) {
					*out_lval = LValue();
				}
				if (left.ToBool()) {
					SkipLogicalRhs(TokenType::LogicalOr);
					left = Destiny::Value(true);
				} else {
					Destiny::Value right = ParseLogicalAnd(nullptr);
					left = Destiny::Value(right.ToBool());
				}
			}
			return left;
		}

		// Level 2: && (short-circuit)
		Destiny::Value ParseLogicalAnd(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseComparison(out_lval);
			while (Match(TokenType::LogicalAnd)) {
				if (out_lval) {
					*out_lval = LValue();
				}
				if (!left.ToBool()) {
					SkipLogicalRhs(TokenType::LogicalAnd);
					left = Destiny::Value(false);
				} else {
					Destiny::Value right = ParseComparison(nullptr);
					left = Destiny::Value(right.ToBool());
				}
			}
			return left;
		}

		// Level 3: == != <> < <= =< > >= =>
		Destiny::Value ParseComparison(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseConcat(out_lval);
			while (true) {
				TokenType t = Peek().type;
				if (t != TokenType::Equal && t != TokenType::EqualType &&
					t != TokenType::NotEqual && t != TokenType::NotEqualType &&
					t != TokenType::Less && t != TokenType::LessEqual &&
					t != TokenType::Greater && t != TokenType::GreaterEqual) {
					break;
				}
				Advance();
				Destiny::Value right = ParseConcat(nullptr);
				if (out_lval) *out_lval = LValue();

				if (!AreValuesComparable(left, right)) {
					_host.RecordError(Destiny::ERROR_NOTCOMPARABLE);
					return Destiny::Value(false);
				}

				int cmp = 0;
				if (left.IsString()) {
					cmp = left.ToString().compare(right.ToString());
				} else if (left.IsBool()) {
					cmp = (left.ToBool() == right.ToBool()) ? 0 : (left.ToBool() ? 1 : -1);
				} else if (left.IsFloat() || right.IsFloat()) {
					double a = left.ToFloat();
					double b = right.ToFloat();
					cmp = (a < b) ? -1 : (a > b) ? 1 : 0;
				} else {
					int64_t a = left.ToInt();
					int64_t b = right.ToInt();
					cmp = (a < b) ? -1 : (a > b) ? 1 : 0;
				}

				switch (t) {
					case TokenType::Equal:
					case TokenType::EqualType:    left = Destiny::Value(cmp == 0); break;
					case TokenType::NotEqual:
					case TokenType::NotEqualType: left = Destiny::Value(cmp != 0); break;
					case TokenType::Less:         left = Destiny::Value(cmp < 0);  break;
					case TokenType::LessEqual:    left = Destiny::Value(cmp <= 0); break;
					case TokenType::Greater:      left = Destiny::Value(cmp > 0);  break;
					case TokenType::GreaterEqual: left = Destiny::Value(cmp >= 0); break;
					default: break;
				}
			}
			return left;
		}

		// Level 4: ..
		Destiny::Value ParseConcat(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseAdditive(out_lval);
			while (Match(TokenType::Concat)) {
				Destiny::Value right = ParseAdditive(nullptr);
				left = Destiny::Value(left.ToString() + right.ToString());
				if (out_lval) *out_lval = LValue();
			}
			return left;
		}

		// Level 5: + - (Note: + auto-concatenates if either side is string)
		Destiny::Value ParseAdditive(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseMultiplicative(out_lval);
			while (true) {
				if (Match(TokenType::Plus)) {
					Destiny::Value right = ParseMultiplicative(nullptr);
					if (out_lval) *out_lval = LValue();
					if (left.IsString() || right.IsString()) {
						left = Destiny::Value(left.ToString() + right.ToString());
					} else if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
						left = (left.IsFloat() || right.IsFloat())
							? Destiny::Value(left.ToFloat() + right.ToFloat())
							: Destiny::Value(left.ToInt() + right.ToInt());
					} else {
						left = Destiny::Value(0);
					}
				} else if (Match(TokenType::Minus)) {
					Destiny::Value right = ParseMultiplicative(nullptr);
					if (out_lval) *out_lval = LValue();
					if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
						left = (left.IsFloat() || right.IsFloat())
							? Destiny::Value(left.ToFloat() - right.ToFloat())
							: Destiny::Value(left.ToInt() - right.ToInt());
					} else {
						left = Destiny::Value(0);
					}
				} else {
					break;
				}
			}
			return left;
		}

		// Level 6: * / %
		Destiny::Value ParseMultiplicative(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseBitOrXorShift(out_lval);
			while (true) {
				if (Match(TokenType::Multiply)) {
					Destiny::Value right = ParseBitOrXorShift(nullptr);
					if (out_lval) *out_lval = LValue();
					if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
						left = (left.IsFloat() || right.IsFloat())
							? Destiny::Value(left.ToFloat() * right.ToFloat())
							: Destiny::Value(left.ToInt() * right.ToInt());
					} else {
						left = Destiny::Value(0);
					}
				} else if (Match(TokenType::Divide)) {
					Destiny::Value right = ParseBitOrXorShift(nullptr);
					if (out_lval) *out_lval = LValue();
					if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
						if (left.IsFloat() || right.IsFloat()) {
							double r = right.ToFloat();
							if (r == 0.0) {
								_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
								left = Destiny::Value(0.0);
							} else {
								left = Destiny::Value(left.ToFloat() / r);
							}
						} else {
							int64_t r = right.ToInt();
							if (r == 0) {
								_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
								left = Destiny::Value(0);
							} else {
								left = Destiny::Value(left.ToInt() / r);
							}
						}
					} else {
						left = Destiny::Value(0);
					}
				} else if (Match(TokenType::Modulo)) {
					Destiny::Value right = ParseBitOrXorShift(nullptr);
					if (out_lval) *out_lval = LValue();
					if (CheckArithmeticOperand(_host, left) && CheckArithmeticOperand(_host, right)) {
						if (left.IsFloat() || right.IsFloat()) {
							double r = right.ToFloat();
							if (r == 0.0) {
								_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
								left = Destiny::Value(0.0);
							} else {
								left = Destiny::Value(std::fmod(left.ToFloat(), r));
							}
						} else {
							int64_t r = right.ToInt();
							if (r == 0) {
								_host.RecordError(Destiny::ERROR_DIVISIONBYZERO);
								left = Destiny::Value(0);
							} else {
								left = Destiny::Value(left.ToInt() % r);
							}
						}
					} else {
						left = Destiny::Value(0);
					}
				} else {
					break;
				}
			}
			return left;
		}

		// Level 7: << >> >>> | ^ (all share priority 7 in Destiny.dll)
		Destiny::Value ParseBitOrXorShift(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseBitAnd(out_lval);
			while (true) {
				TokenType t = Peek().type;
				if (t != TokenType::ShiftLeft && t != TokenType::ShiftRight &&
					t != TokenType::ShiftRightLogical && t != TokenType::BitOr && t != TokenType::BitXor) {
					break;
				}
				Advance();
				Destiny::Value right = ParseBitAnd(nullptr);
				if (out_lval) *out_lval = LValue();
				if (!CheckBinaryOperand(_host, left) || !CheckBinaryOperand(_host, right)) {
					left = Destiny::Value(0);
					continue;
				}
				switch (t) {
					case TokenType::ShiftLeft:
						left = Destiny::Value(left.ToInt() << (right.ToInt() & 31));
						break;
					case TokenType::ShiftRight:
						left = Destiny::Value(left.ToInt() >> (right.ToInt() & 31));
						break;
					case TokenType::ShiftRightLogical:
						left = Destiny::Value(static_cast<int64_t>(static_cast<uint32_t>(left.ToInt()) >> (right.ToInt() & 31)));
						break;
					case TokenType::BitOr:
						left = Destiny::Value(left.ToInt() | right.ToInt());
						break;
					case TokenType::BitXor:
						left = Destiny::Value(left.ToInt() ^ right.ToInt());
						break;
					default:
						break;
				}
			}
			return left;
		}

		// Level 8: & (highest binary operator in Destiny.dll)
		Destiny::Value ParseBitAnd(LValue* out_lval = nullptr) {
			Destiny::Value left = ParseUnary(out_lval);
			while (Match(TokenType::BitAnd)) {
				Destiny::Value right = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				if (CheckBinaryOperand(_host, left) && CheckBinaryOperand(_host, right)) {
					left = Destiny::Value(left.ToInt() & right.ToInt());
				} else {
					left = Destiny::Value(0);
				}
			}
			return left;
		}

		Destiny::Value ParseUnary(LValue* out_lval = nullptr) {
			if (Match(TokenType::LogicalNot)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				return Destiny::Value(!v.ToBool());
			}
			if (Match(TokenType::BitNot)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				if (!CheckBinaryOperand(_host, v)) {
					return Destiny::Value(0);
				}
				return Destiny::Value(~v.ToInt());
			}
			if (Match(TokenType::Minus)) {
				Destiny::Value v = ParseUnary(nullptr);
				if (out_lval) *out_lval = LValue();
				if (!CheckArithmeticOperand(_host, v)) {
					return Destiny::Value(0);
				}
				return v.IsFloat() ? Destiny::Value(-v.ToFloat()) : Destiny::Value(-v.ToInt());
			}
			if (Match(TokenType::Plus)) {
				Destiny::Value v = ParseUnary(out_lval);
				if (v.IsNil()) {
					_host.RecordError(Destiny::ERROR_NOVALUE);
				}
				return v;
			}
			if (Match(TokenType::Increment)) {
				LValue target;
				Destiny::Value v = ParsePostfix(&target);
				if (target.kind == LValue::Kind::None || target.kind == LValue::Kind::ReadOnly) {
					_host.RecordError(Destiny::ERROR_READONLY);
					return v;
				}
				if (!CheckArithmeticOperand(_host, v)) {
					return v;
				}
				Destiny::Value res = v.IsFloat() ? Destiny::Value(v.ToFloat() + 1.0) : Destiny::Value(v.ToInt() + 1);
				AssignLValue(target, res);
				if (out_lval) *out_lval = target;
				return res;
			}
			if (Match(TokenType::Decrement)) {
				LValue target;
				Destiny::Value v = ParsePostfix(&target);
				if (target.kind == LValue::Kind::None || target.kind == LValue::Kind::ReadOnly) {
					_host.RecordError(Destiny::ERROR_READONLY);
					return v;
				}
				if (!CheckArithmeticOperand(_host, v)) {
					return v;
				}
				Destiny::Value res = v.IsFloat() ? Destiny::Value(v.ToFloat() - 1.0) : Destiny::Value(v.ToInt() - 1);
				AssignLValue(target, res);
				if (out_lval) *out_lval = target;
				return res;
			}

			return ParsePostfix(out_lval);
		}

		void AssignLValue(const LValue& lval, const Destiny::Value& val) {
			switch (lval.kind) {
				case LValue::Kind::ReadOnly:
				case LValue::Kind::None:
					_host.RecordError(Destiny::ERROR_READONLY);
					break;
				case LValue::Kind::Variable:
					_vars[lval.name] = val;
					break;
				case LValue::Kind::RmVariable:
					if (lval.index > 0) {
						Game_Variables::Var_t ival = val.IsFloat()
							? static_cast<Game_Variables::Var_t>(std::llround(val.ToFloat()))
							: static_cast<Game_Variables::Var_t>(val.ToInt());
						if (Main_Data::game_variables->Get(lval.index) != ival) {
							Main_Data::game_variables->SetUnclamped(lval.index, ival);
							Game_Map::SetNeedRefreshForVarChange(lval.index);
							RuntimePatches::OnVariableChanged(lval.index);
						}
					} else {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					}
					break;
				case LValue::Kind::RmSwitch:
					if (lval.index > 0) {
						Main_Data::game_switches->Set(lval.index, val.ToBool());
						Game_Map::SetNeedRefreshForSwitchChange(lval.index);
					} else {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					}
					break;
				case LValue::Kind::Dword:
					_host.SetDword(lval.index, val.IsFloat() ? static_cast<int>(std::llround(val.ToFloat())) : static_cast<int>(val.ToInt()));
					break;
				case LValue::Kind::Float:
					_host.SetFloat(lval.index, val.ToFloat());
					break;
				case LValue::Kind::String:
					_host.SetStringVal(lval.index, val.ToString());
					break;
				case LValue::Kind::AuroraPalette:
					if (lval.index < 0 || lval.index > 255) {
						_host.RecordError(Destiny::ERROR_PALETTERANGE);
					} else if (auto* sheet = _host.GetOrCreateSheet(lval.handle)) {
						sheet->palette[lval.index] = static_cast<uint32_t>(val.ToInt());
						sheet->has_palette = true;
						sheet->dirty = true;
						_host.MarkSheetDirty(lval.handle);
					} else {
						_host.RecordError(Destiny::ERROR_PICTURE);
					}
					break;
				case LValue::Kind::AuroraPixel:
					if (auto* sheet = _host.GetOrCreateSheet(lval.handle)) {
						if (lval.index < 0 || lval.index >= sheet->width || lval.index2 < 0 || lval.index2 >= sheet->height) {
							Output::Debug("[Destiny] Pixel write OOB: handle={}, ({}, {}), sheet={}x{}",
								lval.handle, lval.index, lval.index2, sheet->width, sheet->height);
							_host.RecordError(Destiny::ERROR_PIXELRANGE);
						} else {
							sheet->SetPixel(lval.index, lval.index2, static_cast<uint32_t>(val.ToInt()), lval.handle);
							_host.MarkSheetDirty(lval.handle);
						}
					} else {
						_host.RecordError(Destiny::ERROR_PICTURE);
					}
					break;
				case LValue::Kind::AuroraTransparent:
					if (auto* sheet = _host.GetSheet(lval.handle)) {
						sheet->transparent = val.ToBool();
						sheet->dirty = true;
						_host.MarkSheetDirty(lval.handle);
					}
					if (lval.handle > 0 && lval.handle < 10000) {
						Main_Data::game_pictures->GetPicture(lval.handle).data.use_transparent_color = val.ToBool();
					}
					break;
				case LValue::Kind::PictureProp:
					if (lval.handle > 0) {
						auto& pic = Main_Data::game_pictures->GetPicture(lval.handle);
						if (lval.prop_name == "x") {
							pic.data.current_x = val.ToFloat();
							pic.data.finish_x = pic.data.current_x;
						} else if (lval.prop_name == "y") {
							pic.data.current_y = val.ToFloat();
							pic.data.finish_y = pic.data.current_y;
						} else if (lval.prop_name == "mapx") {
							pic.data.start_x = val.ToFloat();
						} else if (lval.prop_name == "mapy") {
							pic.data.start_y = val.ToFloat();
						} else if (lval.prop_name == "movex") {
							pic.data.current_x = val.ToFloat();
						} else if (lval.prop_name == "movey") {
							pic.data.current_y = val.ToFloat();
						} else if (lval.prop_name == "magnify" || lval.prop_name == "zoom" || lval.prop_name == "magnification") {
							pic.data.current_magnify = val.ToFloat();
							pic.data.finish_magnify = pic.data.current_magnify;
							pic.data.maniac_current_magnify_height = pic.data.current_magnify;
							pic.data.maniac_finish_magnify_height = pic.data.current_magnify;
						} else if (lval.prop_name == "transparency" || lval.prop_name == "toptrans") {
							pic.data.current_top_trans = val.ToFloat();
							pic.data.finish_top_trans = pic.data.current_top_trans;
							pic.data.current_bot_trans = pic.data.current_top_trans;
							pic.data.finish_bot_trans = pic.data.current_top_trans;
						} else if (lval.prop_name == "red") {
							pic.data.current_red = val.ToFloat();
							pic.data.finish_red = pic.data.current_red;
						} else if (lval.prop_name == "green") {
							pic.data.current_green = val.ToFloat();
							pic.data.finish_green = pic.data.current_green;
						} else if (lval.prop_name == "blue") {
							pic.data.current_blue = val.ToFloat();
							pic.data.finish_blue = pic.data.current_blue;
						} else if (lval.prop_name == "saturation" || lval.prop_name == "chroma") {
							pic.data.current_sat = val.ToFloat();
							pic.data.finish_sat = pic.data.current_sat;
						} else if (lval.prop_name == "angle" || lval.prop_name == "rotation") {
							pic.data.current_rotation = val.ToFloat();
						} else if (lval.prop_name == "mapmove") {
							pic.data.fixed_to_map = val.ToBool();
						} else if (lval.prop_name == "usemaskcolor") {
							pic.data.use_transparent_color = val.ToBool();
							if (auto* sheet = _host.GetSheet(lval.handle)) {
								sheet->transparent = pic.data.use_transparent_color;
								sheet->dirty = true;
								_host.MarkSheetDirty(lval.handle);
							}
						} else if (lval.prop_name == "action") {
							int act_mode = static_cast<int>(val.ToInt());
							auto& act = _host.GetPictureAction(lval.handle);
							act.action = act_mode;
							pic.data.effect_mode = act_mode;
						} else if (lval.prop_name == "actionstrength") {
							int strength = static_cast<int>(val.ToInt());
							_host.GetPictureAction(lval.handle).strength = strength;
							pic.data.current_effect_power = strength;
							pic.data.finish_effect_power = strength;
						} else if (lval.prop_name == "actionvalue") {
							double rounded = std::round(val.ToFloat() * 1000.0) / 1000.0;
							auto& act = _host.GetPictureAction(lval.handle);
							act.value = static_cast<int>(std::llround(rounded));
							if (pic.data.effect_mode == lcf::rpg::SavePicture::Effect_wave) {
								pic.data.current_waver = rounded;
							} else {
								pic.data.current_rotation = rounded;
							}
						} else {
							_host.RecordError(Destiny::ERROR_READONLY);
						}
					}
					break;
				case LValue::Kind::EventProp:
					if (Game_Character* ch = ResolveCharacterFromHandle(10000 + lval.handle)) {
						int id = lval.handle;
						if (lval.prop_name == "x") {
							ch->SetX(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "y") {
							ch->SetY(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "dir1" || lval.prop_name == "dirmove" || lval.prop_name == "direction") {
							ch->SetDirection(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "dir2" || lval.prop_name == "dirlook" || lval.prop_name == "facing") {
							ch->SetFacing(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "dirflags") {
							int flags = static_cast<int>(val.ToInt());
							ch->SetDirection(flags & 0xFF);
							ch->SetFacing((flags >> 8) & 0xFF);
						} else if (lval.prop_name == "exists") {
							ch->SetActive(val.ToBool());
							if (id != Destiny::HERO_HANDLE && val.ToBool()) {
								if (auto* ev = Game_Map::GetEvent(id)) {
									ev->RefreshPage();
								}
							}
							Game_Map::SetNeedRefresh(true);
						} else if (lval.prop_name == "frame" || lval.prop_name == "framesimple") {
							ch->SetAnimFrame(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "offset") {
							ch->SetRemainingStep(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "charset") {
							ch->SetSpriteGraphic(val.ToString(), ch->GetSpriteIndex());
							_host.InvalidateSheet(10000 + id);
						} else if (lval.prop_name == "charframe") {
							ch->SetSpriteGraphic(ToString(ch->GetSpriteName()), static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "frequency") {
							ch->SetMoveFrequency(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "speed" || lval.prop_name == "movespeed") {
							int spd = static_cast<int>(val.ToInt());
							if (spd < 1 || spd > 6) {
								_host.RecordError(Destiny::ERROR_VALUE);
							} else {
								ch->SetMoveSpeed(spd);
							}
						} else if (lval.prop_name == "transparency") {
							ch->SetTransparency(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "fixdir") {
							ch->SetFacingLocked(val.ToBool());
						} else if (lval.prop_name == "phasing") {
							ch->SetThrough(val.ToBool());
						} else if (lval.prop_name == "stopanimation") {
							ch->SetAnimPaused(val.ToBool());
						} else if (lval.prop_name == "jumptime") {
							ch->SetRemainingStep(static_cast<int>(val.ToInt()));
						} else if (lval.prop_name == "moveroute.repeat") {
							lcf::rpg::MoveRoute mr = ch->GetMoveRoute();
							mr.repeat = val.ToBool();
							ch->SetMoveRoute(mr);
						} else if (lval.prop_name == "moveroute.ignoreifcantmove") {
							lcf::rpg::MoveRoute mr = ch->GetMoveRoute();
							mr.skippable = val.ToBool();
							ch->SetMoveRoute(mr);
						} else if (lval.prop_name == "moveroute.active") {
							ch->SetMoveRouteOverwritten(val.ToBool());
						} else if (lval.prop_name == "moveroute.currentindex") {
							int mr_idx = static_cast<int>(val.ToInt());
							if (ch->IsMoveRouteOverwritten()) {
								int max_idx = static_cast<int>(ch->GetMoveRoute().move_commands.size());
								ch->SetMoveRouteIndex(std::clamp(mr_idx + 1, 0, max_idx));
							}
						} else if (lval.prop_name.rfind("moveroute_cmd.", 0) == 0) {
							lcf::rpg::MoveRoute mr = ch->GetMoveRoute();
							if (lval.index >= 0 && static_cast<size_t>(lval.index) < mr.move_commands.size()) {
								auto& cmd = mr.move_commands[lval.index];
								std::string field = lval.prop_name.substr(14);
								if (field == "command") cmd.command_id = static_cast<int>(val.ToInt());
								else if (field == "switch") cmd.parameter_a = static_cast<int>(val.ToInt());
								else if (field == "charset") cmd.parameter_string = lcf::DBString(val.ToString());
								else if (field == "charframe") cmd.parameter_a = static_cast<int>(val.ToInt());
								else if (field == "sound") cmd.parameter_string = lcf::DBString(val.ToString());
								else if (field == "volume") cmd.parameter_a = static_cast<int>(val.ToInt());
								else if (field == "tempo") cmd.parameter_b = static_cast<int>(val.ToInt());
								else if (field == "panpot") cmd.parameter_c = static_cast<int>(val.ToInt());
								ch->SetMoveRoute(mr);
							} else {
								_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							}
						} else {
							_host.RecordError(Destiny::ERROR_READONLY);
						}
					} else {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					}
					break;
				case LValue::Kind::ActorProp:
					if (auto* actor = Main_Data::game_actors->GetActor(lval.handle)) {
						if (lval.prop_name == "name") actor->SetName(val.ToString());
						else if (lval.prop_name == "degree" || lval.prop_name == "title") actor->SetTitle(val.ToString());
						else if (lval.prop_name == "level") actor->SetLevel(static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "exp") actor->SetExp(static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "hp") actor->SetHp(static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "mp" || lval.prop_name == "sp") actor->SetSp(static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "maxhpdiff") actor->SetBaseMaxHp(actor->GetBaseMaxHp(false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "maxmpdiff" || lval.prop_name == "maxspdiff") actor->SetBaseMaxSp(actor->GetBaseMaxSp(false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "attackdiff") actor->SetBaseAtk(actor->GetBaseAtk(Game_Battler::WeaponAll, false, false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "defensediff") actor->SetBaseDef(actor->GetBaseDef(Game_Battler::WeaponAll, false, false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "minddiff" || lval.prop_name == "spiritdiff") actor->SetBaseSpi(actor->GetBaseSpi(Game_Battler::WeaponAll, false, false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "agilitydiff") actor->SetBaseAgi(actor->GetBaseAgi(Game_Battler::WeaponAll, false, false) + static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "weapon") actor->SetEquipment(1, static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "shield") actor->SetEquipment(2, static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "armor") actor->SetEquipment(3, static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "helmet") actor->SetEquipment(4, static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "accessory") actor->SetEquipment(5, static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "faceset") actor->SetFace(val.ToString(), actor->GetFaceIndex());
						else if (lval.prop_name == "faceframe") actor->SetFace(ToString(actor->GetFaceName()), static_cast<int>(val.ToInt()));
						else if (lval.prop_name == "charset") actor->SetSprite(val.ToString(), actor->GetSpriteIndex(), actor->GetSpriteTransparency() > 0);
						else if (lval.prop_name == "charframe") actor->SetSprite(ToString(actor->GetSpriteName()), static_cast<int>(val.ToInt()), actor->GetSpriteTransparency() > 0);
						else if (lval.prop_name == "transparency") actor->SetSprite(ToString(actor->GetSpriteName()), actor->GetSpriteIndex(), val.ToInt() > 0);
						else _host.RecordError(Destiny::ERROR_READONLY);
					} else {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					}
					break;
				case LValue::Kind::FacesetProp:
					if (lval.prop_name == "position") {
						Main_Data::game_system->SetMessageFaceRightPosition(val.ToBool());
					} else if (lval.prop_name == "flipped" || lval.prop_name == "mirrored") {
						Main_Data::game_system->SetMessageFaceFlipped(val.ToBool());
						_host.InvalidateSheet(Destiny::FACESET_HANDLE);
					} else {
						_host.RecordError(Destiny::ERROR_READONLY);
					}
					break;
				case LValue::Kind::PanoramaProp: {
					Game_Map::Parallax::Params params = Game_Map::Parallax::GetParams();
					if (lval.prop_name == "scrollposx" || lval.prop_name == "scrollposhorizontal") {
						Game_Map::Parallax::SetPositionX(static_cast<int>(val.ToInt()) * 32);
					} else if (lval.prop_name == "scrollposy" || lval.prop_name == "scrollposvertical") {
						Game_Map::Parallax::SetPositionY(static_cast<int>(val.ToInt()) * 32);
					} else if (lval.prop_name == "panx" || lval.prop_name == "panhorizontal") {
						params.scroll_horz = val.ToBool();
						Game_Map::Parallax::ChangeBG(params);
					} else if (lval.prop_name == "pany" || lval.prop_name == "panvertical") {
						params.scroll_vert = val.ToBool();
						Game_Map::Parallax::ChangeBG(params);
					} else if (lval.prop_name == "scrollspeedx" || lval.prop_name == "scrollspeedhorizontal") {
						int spd = static_cast<int>(val.ToInt());
						params.scroll_horz_auto = (spd != 0);
						params.scroll_horz_speed = spd;
						Game_Map::Parallax::ChangeBG(params);
					} else if (lval.prop_name == "scrollspeedy" || lval.prop_name == "scrollspeedvertical") {
						int spd = static_cast<int>(val.ToInt());
						params.scroll_vert_auto = (spd != 0);
						params.scroll_vert_speed = spd;
						Game_Map::Parallax::ChangeBG(params);
					} else {
						_host.RecordError(Destiny::ERROR_READONLY);
					}
					break;
				}
				case LValue::Kind::ScreenProp:
					if (Main_Data::game_screen) {
						const auto& sdata = Main_Data::game_screen->GetSaveData();
						int r = static_cast<int>(sdata.tint_finish_red);
						int g = static_cast<int>(sdata.tint_finish_green);
						int b = static_cast<int>(sdata.tint_finish_blue);
						int s = static_cast<int>(sdata.tint_finish_sat);
						if (lval.prop_name == "red") r = static_cast<int>(val.ToInt());
						else if (lval.prop_name == "green") g = static_cast<int>(val.ToInt());
						else if (lval.prop_name == "blue") b = static_cast<int>(val.ToInt());
						else if (lval.prop_name == "chroma" || lval.prop_name == "saturation") s = static_cast<int>(val.ToInt());
						else {
							_host.RecordError(Destiny::ERROR_READONLY);
							break;
						}
						Main_Data::game_screen->TintScreen(r, g, b, s, 0);
					}
					break;
				case LValue::Kind::MapProp:
					if (lval.prop_name == "screenx") {
						int old_px = Game_Map::GetPositionX() / SCREEN_TILE_SIZE * TILE_SIZE;
						int new_px = std::max(0, static_cast<int>(val.ToInt()));
						Game_Map::SetPositionX(new_px * (SCREEN_TILE_SIZE / TILE_SIZE), false);
						int diff = old_px - (Game_Map::GetPositionX() / SCREEN_TILE_SIZE * TILE_SIZE);
						if (diff != 0) {
							Main_Data::game_pictures->OnMapScrolled(-diff * (SCREEN_TILE_SIZE / TILE_SIZE), 0);
						}
					} else if (lval.prop_name == "screeny") {
						int old_py = Game_Map::GetPositionY() / SCREEN_TILE_SIZE * TILE_SIZE;
						int new_py = std::max(0, static_cast<int>(val.ToInt()));
						Game_Map::SetPositionY(new_py * (SCREEN_TILE_SIZE / TILE_SIZE), false);
						int diff = old_py - (Game_Map::GetPositionY() / SCREEN_TILE_SIZE * TILE_SIZE);
						if (diff != 0) {
							Main_Data::game_pictures->OnMapScrolled(0, -diff * (SCREEN_TILE_SIZE / TILE_SIZE));
						}
					} else {
						_host.RecordError(Destiny::ERROR_READONLY);
					}
					break;
				case LValue::Kind::MouseProp: {
					Point pos = Input::GetMousePosition();
					if (lval.prop_name == "x") {
						pos.x = static_cast<int>(val.ToInt());
					} else if (lval.prop_name == "y") {
						pos.y = static_cast<int>(val.ToInt());
					}
					Input::SetMousePosition(pos.x, pos.y);
					break;
				}
				case LValue::Kind::MapTile: {
					if (lval.index < 0 || lval.index2 < 0 || lval.index >= Game_Map::GetTilesX() || lval.index2 >= Game_Map::GetTilesY()) {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
						break;
					}
					Scene_Map* scene = static_cast<Scene_Map*>(Scene::Find(Scene::Map).get());
					if (scene && scene->spriteset) {
						int chip_id = static_cast<int>(val.ToInt());
						if (lval.prop_name == "upper") {
							scene->spriteset->ReplaceUpRawAt(lval.index, lval.index2, chip_id);
						} else {
							scene->spriteset->ReplaceDownRawAt(lval.index, lval.index2, chip_id, true);
						}
					}
					break;
				}
				case LValue::Kind::DestinyLanguage:
					_host.SetLanguage(static_cast<int>(val.ToInt()));
					break;
				case LValue::Kind::ErrorEnabled:
					if (lval.index < 0 || lval.index >= Destiny::MAX_ERROR_COUNT) {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					} else {
						_host.SetErrorEnabled(lval.index, val.ToBool());
					}
					break;
				case LValue::Kind::ConvertDecimalComma:
					_host.SetDecimalComma(val.ToBool());
					break;
			}
		}

		Destiny::Value ParsePostfix(LValue* out_lval = nullptr) {
			LValue current_lval;
			Destiny::Value expr = ParsePrimary(&current_lval);

			while (true) {
				if (Match(TokenType::Increment)) {
					if (current_lval.kind == LValue::Kind::None || current_lval.kind == LValue::Kind::ReadOnly) {
						_host.RecordError(Destiny::ERROR_READONLY);
					} else if (CheckArithmeticOperand(_host, expr)) {
						Destiny::Value old_val = expr;
						Destiny::Value next_val = expr.IsFloat() ? Destiny::Value(expr.ToFloat() + 1.0) : Destiny::Value(expr.ToInt() + 1);
						AssignLValue(current_lval, next_val);
						expr = old_val;
					}
					current_lval = LValue();
				} else if (Match(TokenType::Decrement)) {
					if (current_lval.kind == LValue::Kind::None || current_lval.kind == LValue::Kind::ReadOnly) {
						_host.RecordError(Destiny::ERROR_READONLY);
					} else if (CheckArithmeticOperand(_host, expr)) {
						Destiny::Value old_val = expr;
						Destiny::Value next_val = expr.IsFloat() ? Destiny::Value(expr.ToFloat() - 1.0) : Destiny::Value(expr.ToInt() - 1);
						AssignLValue(current_lval, next_val);
						expr = old_val;
					}
					current_lval = LValue();
				} else if (Match(TokenType::OpenBracket)) {
					_last_primary_was_this = false;
					Destiny::Value idx_val = EvaluateExpression();
					bool idx_was_this = _last_primary_was_this;
					bool has_second = Match(TokenType::Comma);
					Destiny::Value idx2_val;
					if (has_second) {
						idx2_val = EvaluateExpression();
					}
					if (!Match(TokenType::CloseBracket)) {
						_host.RecordError(Destiny::ERROR_SYNTAX);
					}

					int idx = static_cast<int>(idx_val.ToInt());
					int idx2 = has_second ? static_cast<int>(idx2_val.ToInt()) : 0;

					std::string arr_name = std::move(current_lval.name);
					int parent_handle = current_lval.handle;
					int parent_index = current_lval.index;
					LValue::ObjKind parent_obj_kind = current_lval.obj_kind;
					bool skip_read = (Peek().type == TokenType::Assign);
					current_lval = LValue();

					if (parent_obj_kind == LValue::ObjKind::AuroraPixel) {
						current_lval.kind = LValue::Kind::AuroraPixel;
						current_lval.handle = parent_handle;
						current_lval.index = idx;
						current_lval.index2 = idx2;
						if (skip_read) {
							expr = Destiny::Value(0);
						} else if (auto* sheet = _host.GetOrCreateSheet(parent_handle)) {
							if (idx < 0 || idx >= sheet->width || idx2 < 0 || idx2 >= sheet->height) {
								_host.RecordError(Destiny::ERROR_PIXELRANGE);
								expr = Destiny::Value(0);
							} else {
								expr = Destiny::Value(static_cast<int64_t>(sheet->GetPixel(idx, idx2)));
							}
						} else {
							_host.RecordError(Destiny::ERROR_PICTURE);
							expr = Destiny::Value(0);
						}
					} else if (arr_name == "v") {
						current_lval.kind = LValue::Kind::RmVariable;
						current_lval.index = idx;
						if (idx <= 0) {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						} else {
							expr = Destiny::Value(Main_Data::game_variables->Get(idx));
						}
					} else if (arr_name == "s") {
						current_lval.kind = LValue::Kind::RmSwitch;
						current_lval.index = idx;
						if (idx <= 0) {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(false);
						} else {
							expr = Destiny::Value(Main_Data::game_switches->Get(idx));
						}
					} else if (arr_name == "d") {
						current_lval.kind = LValue::Kind::Dword;
						current_lval.index = idx;
						expr = skip_read ? Destiny::Value(0) : Destiny::Value(_host.GetDword(idx));
					} else if (arr_name == "f") {
						current_lval.kind = LValue::Kind::Float;
						current_lval.index = idx;
						expr = skip_read ? Destiny::Value(0.0) : Destiny::Value(_host.GetFloat(idx));
					} else if (arr_name == "a") {
						current_lval.kind = LValue::Kind::String;
						current_lval.index = idx;
						expr = skip_read ? Destiny::Value("") : Destiny::Value(_host.GetStringVal(idx));
					} else if (arr_name == "mapevent") {
						int actual_id = 0;
						if (idx_was_this || idx == Destiny::THIS_HANDLE) {
							actual_id = ResolveThisEventId();
						} else if (idx == Destiny::HERO_HANDLE || idx == Destiny::BOAT_HANDLE ||
								   idx == Destiny::SHIP_HANDLE || idx == Destiny::AIRSHIP_HANDLE) {
							actual_id = idx;
						} else {
							const auto& events = Game_Map::GetEvents();
							if (idx >= 0 && static_cast<size_t>(idx) < events.size()) {
								actual_id = events[idx].GetId();
							} else {
								_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							}
						}
						current_lval.name = "event_" + std::to_string(actual_id);
						current_lval.handle = actual_id;
						expr = Destiny::Value(actual_id);
					} else if (arr_name == "event") {
						int actual_id = ResolveSpecialEventId(idx, idx_was_this);
						current_lval.name = "event_" + std::to_string(actual_id);
						current_lval.handle = actual_id;
						expr = Destiny::Value(actual_id);
					} else if (arr_name == "picture") {
						current_lval.name = "picture_" + std::to_string(idx);
						current_lval.handle = idx;
						current_lval.obj_kind = LValue::ObjKind::Picture;
						expr = Destiny::Value(idx);
					} else if (arr_name == "actor") {
						current_lval.name = "actor_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "item") {
						current_lval.name = "item_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "skill") {
						current_lval.name = "skill_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "attribute") {
						current_lval.name = "attribute_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "condition") {
						current_lval.name = "condition_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "commonevent") {
						current_lval.name = "commonevent_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "error") {
						current_lval.name = "error_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "file") {
						current_lval.name = "file_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "client") {
						current_lval.name = "client_" + std::to_string(idx);
						current_lval.handle = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name == "map.lower" || arr_name == "map.upper") {
						int layer = (arr_name == "map.upper") ? 1 : 0;
						current_lval.kind = LValue::Kind::MapTile;
						current_lval.index = idx;
						current_lval.index2 = idx2;
						current_lval.prop_name = (layer == 1) ? "upper" : "lower";
						if (idx >= 0 && idx2 >= 0 && idx < Game_Map::GetTilesX() && idx2 < Game_Map::GetTilesY()) {
							const auto& vec = (layer == 1) ? Game_Map::GetMapDataUp() : Game_Map::GetMapDataDown();
							size_t pos = static_cast<size_t>(idx) + static_cast<size_t>(idx2) * Game_Map::GetTilesX();
							expr = pos < vec.size() ? Destiny::Value(static_cast<int64_t>(vec[pos])) : Destiny::Value(0);
						} else {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						}
					} else if (EndsWith(arr_name, ".pixel")) {
						int handle = ResolveAuroraHandle(arr_name);
						current_lval.kind = LValue::Kind::AuroraPixel;
						current_lval.handle = handle;
						current_lval.index = idx;
						current_lval.index2 = idx2;
						if (skip_read) {
							expr = Destiny::Value(0);
						} else if (auto* sheet = _host.GetOrCreateSheet(handle)) {
							if (idx < 0 || idx >= sheet->width || idx2 < 0 || idx2 >= sheet->height) {
								Output::Debug("[Destiny] Pixel read OOB: handle={}, ({}, {}), sheet={}x{}",
									handle, idx, idx2, sheet->width, sheet->height);
								_host.RecordError(Destiny::ERROR_PIXELRANGE);
								expr = Destiny::Value(0);
							} else {
								expr = Destiny::Value(static_cast<int64_t>(sheet->GetPixel(idx, idx2)));
							}
						} else {
							_host.RecordError(Destiny::ERROR_PICTURE);
							expr = Destiny::Value(0);
						}
					} else if (EndsWith(arr_name, ".palette")) {
						int handle = ResolveAuroraHandle(arr_name);
						current_lval.kind = LValue::Kind::AuroraPalette;
						current_lval.handle = handle;
						current_lval.index = idx;
						if (skip_read) {
							expr = Destiny::Value(0);
						} else if (auto* sheet = _host.GetOrCreateSheet(handle)) {
							if (idx < 0 || idx > 255) {
								_host.RecordError(Destiny::ERROR_PALETTERANGE);
								expr = Destiny::Value(0);
							} else {
								expr = Destiny::Value(static_cast<int64_t>(sheet->palette[idx]));
							}
						} else {
							_host.RecordError(Destiny::ERROR_PICTURE);
							expr = Destiny::Value(0);
						}
					} else if (EndsWith(arr_name, ".moveroute")) {
						current_lval.name = arr_name + "_cmd";
						current_lval.handle = parent_handle;
						current_lval.index = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name.rfind("actor_", 0) == 0 && EndsWith(arr_name, ".levelattribute")) {
						int actor_id = std::atoi(arr_name.c_str() + 6);
						current_lval.name = arr_name + "_lvl";
						current_lval.handle = actor_id;
						current_lval.index = idx;
						expr = Destiny::Value(idx);
					} else if (arr_name.rfind("actor_", 0) == 0 && EndsWith(arr_name, ".skill")) {
						int actor_id = std::atoi(arr_name.c_str() + 6);
						current_lval.kind = LValue::Kind::ReadOnly;
						if (auto* actor = Main_Data::game_actors->GetActor(actor_id)) {
							const auto& sk = actor->GetSkills();
							if (idx >= 0 && static_cast<size_t>(idx) < sk.size()) {
								expr = Destiny::Value(static_cast<int64_t>(sk[idx]));
							} else {
								_host.RecordError(Destiny::ERROR_ARRAYBOUND);
								expr = Destiny::Value(0);
							}
						}
					} else if (arr_name.rfind("actor_", 0) == 0 && EndsWith(arr_name, ".condition")) {
						int actor_id = std::atoi(arr_name.c_str() + 6);
						current_lval.kind = LValue::Kind::ReadOnly;
						if (auto* actor = Main_Data::game_actors->GetActor(actor_id)) {
							auto states = actor->GetInflictedStates();
							if (idx >= 0 && static_cast<size_t>(idx) < states.size()) {
								expr = Destiny::Value(static_cast<int64_t>(states[idx]));
							} else {
								_host.RecordError(Destiny::ERROR_ARRAYBOUND);
								expr = Destiny::Value(0);
							}
						}
					} else if (arr_name.rfind("actor_", 0) == 0 && EndsWith(arr_name, ".conditioneffect")) {
						int actor_id = std::atoi(arr_name.c_str() + 6);
						current_lval.kind = LValue::Kind::ReadOnly;
						const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, actor_id);
						if (db && idx >= 1 && static_cast<size_t>(idx) <= lcf::Data::states.size()) {
							int eff = static_cast<size_t>(idx) <= db->state_ranks.size() ? db->state_ranks[idx - 1] : 2;
							expr = Destiny::Value(eff);
						} else {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						}
					} else if (arr_name.rfind("actor_", 0) == 0 && EndsWith(arr_name, ".attributeeffect")) {
						int actor_id = std::atoi(arr_name.c_str() + 6);
						current_lval.kind = LValue::Kind::ReadOnly;
						const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, actor_id);
						if (db && idx >= 1 && static_cast<size_t>(idx) <= lcf::Data::attributes.size()) {
							int eff = static_cast<size_t>(idx) <= db->attribute_ranks.size() ? db->attribute_ranks[idx - 1] : 2;
							expr = Destiny::Value(eff);
						} else {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						}
					} else if (EndsWith(arr_name, ".learnableskill")) {
						current_lval.kind = LValue::Kind::ReadOnly;
						const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, parent_handle);
						int found_id = 0;
						int rem = idx;
						if (db) {
							for (const auto& l : db->skills) {
								if (l.level == parent_index) {
									if (rem-- == 0) {
										found_id = l.skill_id;
										break;
									}
								}
							}
						}
						expr = Destiny::Value(found_id);
					} else if (arr_name.rfind("attribute_", 0) == 0 && EndsWith(arr_name, ".rate")) {
						int attr_id = std::atoi(arr_name.c_str() + 10);
						current_lval.kind = LValue::Kind::ReadOnly;
						const auto* attr = lcf::ReaderUtil::GetElement(lcf::Data::attributes, attr_id);
						if (attr && idx >= 0 && idx < 5) {
							int rates[5] = { attr->a_rate, attr->b_rate, attr->c_rate, attr->d_rate, attr->e_rate };
							expr = Destiny::Value(rates[idx]);
						} else {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						}
					} else if (arr_name.rfind("condition_", 0) == 0 && EndsWith(arr_name, ".chance")) {
						int cond_id = std::atoi(arr_name.c_str() + 10);
						current_lval.kind = LValue::Kind::ReadOnly;
						const auto* st = lcf::ReaderUtil::GetElement(lcf::Data::states, cond_id);
						if (st && idx >= 0 && idx < 5) {
							int chances[5] = { st->a_rate, st->b_rate, st->c_rate, st->d_rate, st->e_rate };
							expr = Destiny::Value(chances[idx]);
						} else {
							_host.RecordError(Destiny::ERROR_ARRAYBOUND);
							expr = Destiny::Value(0);
						}
					} else {
						expr = Destiny::Value();
					}
					_last_primary_was_this = false;
				} else if (Match(TokenType::Dot)) {
					const std::string& member = Advance().text;

					if (Match(TokenType::OpenParen)) {
						std::vector<Destiny::Value> args;
						std::vector<int> arg_bytes;
						if (Peek().type != TokenType::CloseParen) {
							args.reserve(4);
							arg_bytes.reserve(4);
							do {
								_last_int_bytes = 4;
								args.push_back(EvaluateExpression());
								arg_bytes.push_back(_last_int_bytes);
							} while (Match(TokenType::Comma));
						}
						if (!Match(TokenType::CloseParen)) {
							_host.RecordError(Destiny::ERROR_SYNTAX);
						}
						expr = CallMethod(current_lval.name, member, args, arg_bytes, current_lval.handle, current_lval.index);
						current_lval.kind = LValue::Kind::None;
						current_lval.obj_kind = LValue::ObjKind::None;
						current_lval.name.push_back('.');
						current_lval.name.append(member);
						_last_primary_was_this = false;
					} else if (current_lval.obj_kind == LValue::ObjKind::Picture && member == "aurorasheet") {
						current_lval.kind = LValue::Kind::ReadOnly;
						current_lval.obj_kind = LValue::ObjKind::AuroraSheet;
						current_lval.name.append(".aurorasheet");
						expr = Destiny::Value(current_lval.handle);
						_last_primary_was_this = false;
					} else if (current_lval.obj_kind == LValue::ObjKind::AuroraSheet && member == "pixel") {
						current_lval.kind = LValue::Kind::None;
						current_lval.obj_kind = LValue::ObjKind::AuroraPixel;
						expr = Destiny::Value();
						_last_primary_was_this = false;
					} else if (current_lval.obj_kind == LValue::ObjKind::AuroraSheet && member == "palette") {
						current_lval.kind = LValue::Kind::None;
						current_lval.obj_kind = LValue::ObjKind::AuroraPalette;
						expr = Destiny::Value();
						_last_primary_was_this = false;
					} else {
						LValue prop_lval;
						prop_lval.handle = current_lval.handle;
						prop_lval.index = current_lval.index;
						expr = GetProperty(current_lval.name, member, &prop_lval);
						std::string next_name;
						next_name.reserve(current_lval.name.size() + 1 + member.size());
						next_name.assign(current_lval.name);
						next_name.push_back('.');
						next_name.append(member);
						current_lval = std::move(prop_lval);
						current_lval.name = std::move(next_name);
						_last_primary_was_this = false;
					}
				} else {
					break;
				}
			}

			if (out_lval) {
				*out_lval = current_lval;
			}
			return expr;
		}

		Destiny::Value ParsePrimary(LValue* out_lval) {
			_last_primary_was_this = false;

			if (Match(TokenType::KwTrue)) return Destiny::Value(true);
			if (Match(TokenType::KwFalse)) return Destiny::Value(false);
			if (Match(TokenType::KwNull)) return Destiny::Value();

			if (Peek().type == TokenType::Number) {
				return Advance().val;
			}
			if (Peek().type == TokenType::String) {
				return Advance().val;
			}
			if (Peek().type == TokenType::InterpString) {
				std::string raw = Advance().val.ToString();
				return Destiny::Value(InterpolateHereDoc(raw));
			}

			if (Peek().type == TokenType::Identifier) {
				const std::string& name = Advance().text;

				if (out_lval) {
					out_lval->kind = LValue::Kind::Variable;
					out_lval->name = name;
				}

				// Fast-path built-in 1-char array objects (v, s, d, f, a)
				if (name.size() == 1) {
					char ch = name[0];
					if (ch == 'v' || ch == 's' || ch == 'd' || ch == 'f' || ch == 'a') {
						return Destiny::Value();
					}
				}

				if (name == "true") return Destiny::Value(true);
				if (name == "false") return Destiny::Value(false);

				// Special event constants
				if (name == "hero") {
					if (out_lval) { out_lval->name = "event_10001"; out_lval->handle = Destiny::HERO_HANDLE; }
					return Destiny::Value(Destiny::HERO_HANDLE);
				}
				if (name == "boat") {
					if (out_lval) { out_lval->name = "event_10002"; out_lval->handle = Destiny::BOAT_HANDLE; }
					return Destiny::Value(Destiny::BOAT_HANDLE);
				}
				if (name == "ship") {
					if (out_lval) { out_lval->name = "event_10003"; out_lval->handle = Destiny::SHIP_HANDLE; }
					return Destiny::Value(Destiny::SHIP_HANDLE);
				}
				if (name == "airship") {
					if (out_lval) { out_lval->name = "event_10004"; out_lval->handle = Destiny::AIRSHIP_HANDLE; }
					return Destiny::Value(Destiny::AIRSHIP_HANDLE);
				}
				if (name == "this") {
					_last_primary_was_this = true;
					int id = ResolveThisEventId();
					if (out_lval) { out_lval->name = "event_" + std::to_string(id); out_lval->handle = id; }
					return Destiny::Value(id);
				}

				// Virtual Keys (prefix-guarded)
				if (name.size() > 3 && name.compare(0, 3, "vk_") == 0) {
					if (name.size() == 4 && std::isdigit(static_cast<unsigned char>(name[3]))) {
						return Destiny::Value(static_cast<int64_t>(name[3]));
					}
					if (name.size() == 4 && std::isalpha(static_cast<unsigned char>(name[3]))) {
						return Destiny::Value(static_cast<int64_t>(std::toupper(static_cast<unsigned char>(name[3]))));
					}
					if (name.compare(0, 4, "vk_f") == 0 && name.size() >= 5 && name.size() <= 6) {
						int fn = std::atoi(name.c_str() + 4);
						if (fn >= 1 && fn <= 12) return Destiny::Value(111 + fn);
					}
					if (name.size() == 10 && name.compare(0, 9, "vk_numpad") == 0 && std::isdigit(static_cast<unsigned char>(name[9]))) {
						return Destiny::Value(96 + (name[9] - '0'));
					}
					if (name == "vk_lbutton") return Destiny::Value(1);
					if (name == "vk_rbutton") return Destiny::Value(2);
					if (name == "vk_mbutton") return Destiny::Value(4);
					if (name == "vk_back") return Destiny::Value(8);
					if (name == "vk_tab") return Destiny::Value(9);
					if (name == "vk_return") return Destiny::Value(13);
					if (name == "vk_shift") return Destiny::Value(16);
					if (name == "vk_control") return Destiny::Value(17);
					if (name == "vk_menu") return Destiny::Value(18);
					if (name == "vk_pause") return Destiny::Value(19);
					if (name == "vk_capital") return Destiny::Value(20);
					if (name == "vk_escape") return Destiny::Value(27);
					if (name == "vk_space") return Destiny::Value(32);
					if (name == "vk_pgup") return Destiny::Value(33);
					if (name == "vk_pgdn") return Destiny::Value(34);
					if (name == "vk_end") return Destiny::Value(35);
					if (name == "vk_home") return Destiny::Value(36);
					if (name == "vk_left") return Destiny::Value(37);
					if (name == "vk_up") return Destiny::Value(38);
					if (name == "vk_right") return Destiny::Value(39);
					if (name == "vk_down") return Destiny::Value(40);
					if (name == "vk_print") return Destiny::Value(44);
					if (name == "vk_insert") return Destiny::Value(45);
					if (name == "vk_delete") return Destiny::Value(46);
					if (name == "vk_multiply") return Destiny::Value(106);
					if (name == "vk_add") return Destiny::Value(107);
					if (name == "vk_subtract") return Destiny::Value(109);
					if (name == "vk_decimal") return Destiny::Value(110);
					if (name == "vk_divide") return Destiny::Value(111);
					if (name == "vk_numlock") return Destiny::Value(144);
					if (name == "vk_scroll") return Destiny::Value(145);
				}
				// Move Command constants (prefix-guarded)
				if (name.size() > 3 && name.compare(0, 3, "mc_") == 0) {
					if (name == "mc_stepup" || name == "mc_moveup") return Destiny::Value(0);
					if (name == "mc_stepright" || name == "mc_moveright") return Destiny::Value(1);
					if (name == "mc_stepdown" || name == "mc_movedown") return Destiny::Value(2);
					if (name == "mc_stepleft" || name == "mc_moveleft") return Destiny::Value(3);
					if (name == "mc_steprightup" || name == "mc_stepupright" || name == "mc_moverightup" || name == "mc_moveupright") return Destiny::Value(4);
					if (name == "mc_steprightdown" || name == "mc_stepdownright" || name == "mc_moverightdown" || name == "mc_movedownright") return Destiny::Value(5);
					if (name == "mc_stepleftdown" || name == "mc_stepdownleft" || name == "mc_moveleftdown" || name == "mc_movedownleft") return Destiny::Value(6);
					if (name == "mc_stepleftup" || name == "mc_stepupleft" || name == "mc_moveleftup" || name == "mc_moveupleft") return Destiny::Value(7);
					if (name == "mc_steprandom" || name == "mc_moverandom") return Destiny::Value(8);
					if (name == "mc_steptowardhero" || name == "mc_movetowardhero") return Destiny::Value(9);
					if (name == "mc_stepawayfromhero" || name == "mc_moveawayfromhero") return Destiny::Value(10);
					if (name == "mc_stepforward" || name == "mc_moveforward") return Destiny::Value(11);
					if (name == "mc_faceup" || name == "mc_lookup") return Destiny::Value(12);
					if (name == "mc_faceright" || name == "mc_lookright") return Destiny::Value(13);
					if (name == "mc_facedown" || name == "mc_lookdown") return Destiny::Value(14);
					if (name == "mc_faceleft" || name == "mc_lookleft") return Destiny::Value(15);
					if (name == "mc_turn90right" || name == "mc_turnright") return Destiny::Value(16);
					if (name == "mc_turn90left" || name == "mc_turnleft") return Destiny::Value(17);
					if (name == "mc_turn180") return Destiny::Value(18);
					if (name == "mc_turn90random" || name == "mc_turnrandom") return Destiny::Value(19);
					if (name == "mc_facerandom" || name == "mc_lookrandom") return Destiny::Value(20);
					if (name == "mc_facetowardhero" || name == "mc_looktowardhero") return Destiny::Value(21);
					if (name == "mc_faceawayfromhero" || name == "mc_lookawayfromhero") return Destiny::Value(22);
					if (name == "mc_wait") return Destiny::Value(23);
					if (name == "mc_beginjump") return Destiny::Value(24);
					if (name == "mc_endjump") return Destiny::Value(25);
					if (name == "mc_lockfacing" || name == "mc_fixdir") return Destiny::Value(26);
					if (name == "mc_unlockfacing" || name == "mc_unfixdir") return Destiny::Value(27);
					if (name == "mc_increasespeed" || name == "mc_speedup") return Destiny::Value(28);
					if (name == "mc_decreasespeed" || name == "mc_speeddown") return Destiny::Value(29);
					if (name == "mc_increasefrequency" || name == "mc_frequp") return Destiny::Value(30);
					if (name == "mc_decreasefrequency" || name == "mc_freqdown") return Destiny::Value(31);
					if (name == "mc_switchon") return Destiny::Value(32);
					if (name == "mc_switchoff") return Destiny::Value(33);
					if (name == "mc_changegraphic") return Destiny::Value(34);
					if (name == "mc_playsound") return Destiny::Value(35);
					if (name == "mc_phasingon" || name == "mc_throughon") return Destiny::Value(36);
					if (name == "mc_phasingoff" || name == "mc_throughoff") return Destiny::Value(37);
					if (name == "mc_stopanimation") return Destiny::Value(38);
					if (name == "mc_startanimation") return Destiny::Value(39);
					if (name == "mc_increasetransparency") return Destiny::Value(40);
					if (name == "mc_decreasetransparency") return Destiny::Value(41);
				}

				// Angle format constants
				if (name == "deg") return Destiny::Value(1);
				if (name == "rad") return Destiny::Value(2);
				if (name == "grad") return Destiny::Value(3);
				if (name == "rpg") return Destiny::Value(4);

				// String special chars
				if (name == "lf") return Destiny::Value(std::string("\n"));
				if (name == "cr") return Destiny::Value(std::string("\r"));
				if (name == "crlf") return Destiny::Value(std::string("\r\n"));
				if (name == "quote") return Destiny::Value(std::string("\""));

				// File constants
				if (name == "file_read") return Destiny::Value(Destiny::FILE_READ);
				if (name == "file_write") return Destiny::Value(Destiny::FILE_WRITE);
				if (name == "file_append") return Destiny::Value(Destiny::FILE_APPEND);
				if (name == "filepos_begin") return Destiny::Value(0);
				if (name == "filepos_current") return Destiny::Value(1);
				if (name == "filepos_end") return Destiny::Value(2);
				if (name == "file_attribute_readonly") return Destiny::Value(0x01);
				if (name == "file_attribute_hidden") return Destiny::Value(0x02);
				if (name == "file_attribute_system") return Destiny::Value(0x04);
				if (name == "file_attribute_directory") return Destiny::Value(0x10);
				if (name == "file_attribute_archive") return Destiny::Value(0x20);
				if (name == "file_attribute_normal") return Destiny::Value(0x80);

				// Data type constants (official Destiny.dll IDs)
				if (name == "type_variable") return Destiny::Value(Destiny::TYPE_VARIABLE);
				if (name == "type_switch" || name == "type_bool") return Destiny::Value(Destiny::TYPE_SWITCH);
				if (name == "type_dword") return Destiny::Value(Destiny::TYPE_DWORD);
				if (name == "type_double" || name == "type_float") return Destiny::Value(Destiny::TYPE_DOUBLE);
				if (name == "type_string") return Destiny::Value(Destiny::TYPE_STRING);
				if (name == "type_byte") return Destiny::Value(Destiny::TYPE_BYTE);
				if (name == "type_word") return Destiny::Value(Destiny::TYPE_WORD);

				// Socket constants
				if (name == "sock_destiny") return Destiny::Value(Destiny::SOCKET_DESTINY);
				if (name == "sock_raw") return Destiny::Value(Destiny::SOCKET_RAW);
				if (name == "next_free_socket") return Destiny::Value(Destiny::NEXT_FREE_SOCKET);
				if (name == "state_error") return Destiny::Value(Destiny::STATE_ERROR);
				if (name == "state_closed") return Destiny::Value(Destiny::STATE_CLOSED);
				if (name == "state_connected") return Destiny::Value(Destiny::STATE_CONNECTED);
				if (name == "state_listening") return Destiny::Value(Destiny::STATE_LISTENING);
				if (name == "state_closing") return Destiny::Value(Destiny::STATE_CLOSING);
				if (name == "state_connecting") return Destiny::Value(Destiny::STATE_CONNECTING);
				if (name == "socketflag_notblocking") return Destiny::Value(1);

				// Picture action & direction constants
				if (name == "action_none") return Destiny::Value(0);
				if (name == "action_rotation") return Destiny::Value(1);
				if (name == "action_ripple") return Destiny::Value(2);
				if (name == "dir_up") return Destiny::Value(0);
				if (name == "dir_right") return Destiny::Value(1);
				if (name == "dir_down") return Destiny::Value(2);
				if (name == "dir_left") return Destiny::Value(3);
				if (name == "dir_up_right" || name == "dir_right_up") return Destiny::Value(4);
				if (name == "dir_down_right" || name == "dir_right_down") return Destiny::Value(5);
				if (name == "dir_down_left" || name == "dir_left_down") return Destiny::Value(6);
				if (name == "dir_up_left" || name == "dir_left_up") return Destiny::Value(7);
				if (name == "eventframe_left") return Destiny::Value(0);
				if (name == "eventframe_normal") return Destiny::Value(1);
				if (name == "eventframe_right") return Destiny::Value(2);
				if (name == "eventframe_normal2") return Destiny::Value(3);
				if (name == "scrolltype_normal") return Destiny::Value(0);
				if (name == "scrolltype_vertical") return Destiny::Value(1);
				if (name == "scrolltype_horizontal") return Destiny::Value(2);
				if (name == "scrolltype_both") return Destiny::Value(3);

				// Key event constants
				if (name == "keyeventf_keydown") return Destiny::Value(Destiny::KEYSTATE_DOWN);
				if (name == "keyeventf_keyup") return Destiny::Value(Destiny::KEYSTATE_UP);

				// Language & calendar constants
				if (name == "language_german") return Destiny::Value(0);
				if (name == "language_english") return Destiny::Value(1);
				if (name == "sunday") return Destiny::Value(0);
				if (name == "monday") return Destiny::Value(1);
				if (name == "tuesday") return Destiny::Value(2);
				if (name == "wednesday") return Destiny::Value(3);
				if (name == "thursday") return Destiny::Value(4);
				if (name == "friday") return Destiny::Value(5);
				if (name == "saturday") return Destiny::Value(6);
				if (name == "january") return Destiny::Value(1);
				if (name == "february") return Destiny::Value(2);
				if (name == "march") return Destiny::Value(3);
				if (name == "april") return Destiny::Value(4);
				if (name == "may") return Destiny::Value(5);
				if (name == "june") return Destiny::Value(6);
				if (name == "july") return Destiny::Value(7);
				if (name == "august") return Destiny::Value(8);
				if (name == "september") return Destiny::Value(9);
				if (name == "october") return Destiny::Value(10);
				if (name == "november") return Destiny::Value(11);
				if (name == "december") return Destiny::Value(12);

				// Database constants (Attribute, CommonEvent, Condition, Item, Skill)
				if (name == "attributetype_weapon") return Destiny::Value(0);
				if (name == "attributetype_magic") return Destiny::Value(1);
				if (name == "effect_a") return Destiny::Value(0);
				if (name == "effect_b") return Destiny::Value(1);
				if (name == "effect_c") return Destiny::Value(2);
				if (name == "effect_d") return Destiny::Value(3);
				if (name == "effect_e") return Destiny::Value(4);
				if (name == "callmode_auto" || name == "callmode_autostart") return Destiny::Value(3);
				if (name == "callmode_parallel" || name == "callmode_parallelprocess") return Destiny::Value(4);
				if (name == "callmode_call") return Destiny::Value(5);
				if (name == "conditiontype_combat") return Destiny::Value(0);
				if (name == "conditiontype_movement") return Destiny::Value(1);
				if (name == "conditionlimitation_none") return Destiny::Value(0);
				if (name == "conditionlimitation_noaction") return Destiny::Value(1);
				if (name == "conditionlimitation_attackenemy") return Destiny::Value(2);
				if (name == "conditionlimitation_attackally") return Destiny::Value(3);
				if (name == "itemtype_common") return Destiny::Value(0);
				if (name == "itemtype_weapon") return Destiny::Value(1);
				if (name == "itemtype_shield") return Destiny::Value(2);
				if (name == "itemtype_armor") return Destiny::Value(3);
				if (name == "itemtype_helmet") return Destiny::Value(4);
				if (name == "itemtype_accessory") return Destiny::Value(5);
				if (name == "itemtype_medicine") return Destiny::Value(6);
				if (name == "itemtype_book") return Destiny::Value(7);
				if (name == "itemtype_material") return Destiny::Value(8);
				if (name == "itemtype_unique") return Destiny::Value(9);
				if (name == "itemtype_switch") return Destiny::Value(10);
				if (name == "itemscope_singleally") return Destiny::Value(0);
				if (name == "itemscope_allallies") return Destiny::Value(1);
				if (name == "infinite_uses") return Destiny::Value(0);
				if (name == "skilltype_normal") return Destiny::Value(0);
				if (name == "skilltype_teleport") return Destiny::Value(1);
				if (name == "skilltype_escape") return Destiny::Value(2);
				if (name == "skilltype_switch") return Destiny::Value(3);
				if (name == "skillscope_singleenemy") return Destiny::Value(0);
				if (name == "skillscope_allenemies") return Destiny::Value(1);
				if (name == "skillscope_self") return Destiny::Value(2);
				if (name == "skillscope_singleally") return Destiny::Value(3);
				if (name == "skillscope_allallies") return Destiny::Value(4);

				// Command constants
				if (name == "disable") return Destiny::Value(0);
				if (name == "enable") return Destiny::Value(1);
				if (name == "state_wholeparty") return Destiny::Value(0);
				if (name == "messageformat_normal") return Destiny::Value(0);
				if (name == "messageformat_transparent") return Destiny::Value(1);
				if (name == "messageposition_top") return Destiny::Value(0);
				if (name == "messageposition_middle") return Destiny::Value(1);
				if (name == "messageposition_bottom") return Destiny::Value(2);
				if (name == "faceposition_left") return Destiny::Value(0);
				if (name == "faceposition_right") return Destiny::Value(1);
				if (name == "operation_on") return Destiny::Value(0);
				if (name == "operation_off") return Destiny::Value(1);
				if (name == "operation_toggle") return Destiny::Value(2);
				if (name == "operation_set") return Destiny::Value(0);
				if (name == "operation_add") return Destiny::Value(1);
				if (name == "operation_subtract") return Destiny::Value(2);
				if (name == "operation_multiply") return Destiny::Value(3);
				if (name == "operation_divide") return Destiny::Value(4);
				if (name == "operation_modulo") return Destiny::Value(5);
				if (name == "weather_none") return Destiny::Value(Game_Screen::Weather_None);
				if (name == "weather_rain") return Destiny::Value(Game_Screen::Weather_Rain);
				if (name == "weather_snow") return Destiny::Value(Game_Screen::Weather_Snow);
				if (name == "weather_fog") return Destiny::Value(Game_Screen::Weather_Fog);
				if (name == "weather_sandstorm") return Destiny::Value(Game_Screen::Weather_Sandstorm);
				if (name == "weatherstrength_weak") return Destiny::Value(0);
				if (name == "weatherstrength_normal") return Destiny::Value(1);
				if (name == "weatherstrength_strong") return Destiny::Value(2);
				if (name == "display_stretch") return Destiny::Value(0);
				if (name == "display_repeat") return Destiny::Value(1);
				if (name == "font_rmg2000") return Destiny::Value(0);
				if (name == "font_rm2000") return Destiny::Value(1);
				if (name == "ability_maxhp") return Destiny::Value(0);
				if (name == "ability_maxmp") return Destiny::Value(1);
				if (name == "ability_attack") return Destiny::Value(2);
				if (name == "ability_defense") return Destiny::Value(3);
				if (name == "ability_mind") return Destiny::Value(4);
				if (name == "ability_agility") return Destiny::Value(5);
				if (name == "equipment_all") return Destiny::Value(0);
				if (name == "equipment_weapon") return Destiny::Value(1);
				if (name == "equipment_shield") return Destiny::Value(2);
				if (name == "equipment_armor") return Destiny::Value(3);
				if (name == "equipment_helmet") return Destiny::Value(4);
				if (name == "equipment_accessory") return Destiny::Value(5);

				// All 69 error constants (prefix-guarded: ERROR_* and DESTINYERROR_* aliases)
				if ((name.size() > 6 && name.compare(0, 6, "error_") == 0) ||
					(name.size() > 13 && name.compare(0, 13, "destinyerror_") == 0)) {
					auto check_err = [&](std::string_view suffix, int code) -> bool {
						return (name.size() == 6 + suffix.size() && name.compare(0, 6, "error_") == 0 && name.compare(6, suffix.size(), suffix) == 0)
							|| (name.size() == 13 + suffix.size() && name.compare(0, 13, "destinyerror_") == 0 && name.compare(13, suffix.size(), suffix) == 0);
					};
					if (check_err("unknown", Destiny::ERROR_UNKNOWN)) return Destiny::Value(Destiny::ERROR_UNKNOWN);
					if (check_err("syntax", Destiny::ERROR_SYNTAX)) return Destiny::Value(Destiny::ERROR_SYNTAX);
					if (check_err("novalue", Destiny::ERROR_NOVALUE)) return Destiny::Value(Destiny::ERROR_NOVALUE);
					if (check_err("unknownname", Destiny::ERROR_UNKNOWNNAME)) return Destiny::Value(Destiny::ERROR_UNKNOWNNAME);
					if (check_err("convert", Destiny::ERROR_CONVERT)) return Destiny::Value(Destiny::ERROR_CONVERT);
					if (check_err("readonly", Destiny::ERROR_READONLY)) return Destiny::Value(Destiny::ERROR_READONLY);
					if (check_err("arraybound", Destiny::ERROR_ARRAYBOUND)) return Destiny::Value(Destiny::ERROR_ARRAYBOUND);
					if (check_err("range", Destiny::ERROR_RANGE)) return Destiny::Value(Destiny::ERROR_RANGE);
					if (check_err("memory", Destiny::ERROR_MEMORY)) return Destiny::Value(Destiny::ERROR_MEMORY);
					if (check_err("value", Destiny::ERROR_VALUE)) return Destiny::Value(Destiny::ERROR_VALUE);
					if (check_err("binaryfloat", Destiny::ERROR_BINARYFLOAT)) return Destiny::Value(Destiny::ERROR_BINARYFLOAT);
					if (check_err("calcswitch", Destiny::ERROR_CALCSWITCH)) return Destiny::Value(Destiny::ERROR_CALCSWITCH);
					if (check_err("calcstring", Destiny::ERROR_CALCSTRING)) return Destiny::Value(Destiny::ERROR_CALCSTRING);
					if (check_err("floaterror", Destiny::ERROR_FLOATERROR)) return Destiny::Value(Destiny::ERROR_FLOATERROR);
					if (check_err("floatlength", Destiny::ERROR_FLOATLENGTH)) return Destiny::Value(Destiny::ERROR_FLOATLENGTH);
					if (check_err("divisionbyzero", Destiny::ERROR_DIVISIONBYZERO)) return Destiny::Value(Destiny::ERROR_DIVISIONBYZERO);
					if (check_err("stringformat", Destiny::ERROR_STRINGFORMAT)) return Destiny::Value(Destiny::ERROR_STRINGFORMAT);
					if (check_err("stringrange", Destiny::ERROR_STRINGRANGE)) return Destiny::Value(Destiny::ERROR_STRINGRANGE);
					if (check_err("picture", Destiny::ERROR_PICTURE)) return Destiny::Value(Destiny::ERROR_PICTURE);
					if (check_err("pixelrange", Destiny::ERROR_PIXELRANGE)) return Destiny::Value(Destiny::ERROR_PIXELRANGE);
					if (check_err("samepicture", Destiny::ERROR_SAMEPICTURE)) return Destiny::Value(Destiny::ERROR_SAMEPICTURE);
					if (check_err("paletterange", Destiny::ERROR_PALETTERANGE)) return Destiny::Value(Destiny::ERROR_PALETTERANGE);
					if (check_err("socketstartup", Destiny::ERROR_SOCKETSTARTUP)) return Destiny::Value(Destiny::ERROR_SOCKETSTARTUP);
					if (check_err("nofreesocket", Destiny::ERROR_NOFREESOCKET)) return Destiny::Value(Destiny::ERROR_NOFREESOCKET);
					if (check_err("cantcreatesocket", Destiny::ERROR_CANTCREATESOCKET)) return Destiny::Value(Destiny::ERROR_CANTCREATESOCKET);
					if (check_err("socketstillopen", Destiny::ERROR_SOCKETSTILLOPEN)) return Destiny::Value(Destiny::ERROR_SOCKETSTILLOPEN);
					if (check_err("socketnotopen", Destiny::ERROR_SOCKETNOTOPEN)) return Destiny::Value(Destiny::ERROR_SOCKETNOTOPEN);
					if (check_err("cantconnect", Destiny::ERROR_CANTCONNECT)) return Destiny::Value(Destiny::ERROR_CANTCONNECT);
					if (check_err("sockettype", Destiny::ERROR_SOCKETTYPE)) return Destiny::Value(Destiny::ERROR_SOCKETTYPE);
					if (check_err("socketerror", Destiny::ERROR_SOCKETERROR)) return Destiny::Value(Destiny::ERROR_SOCKETERROR);
					if (check_err("oob", Destiny::ERROR_OOB)) return Destiny::Value(Destiny::ERROR_OOB);
					if (check_err("stringtoolong", Destiny::ERROR_STRINGTOOLONG)) return Destiny::Value(Destiny::ERROR_STRINGTOOLONG);
					if (check_err("nofreefilehandle", Destiny::ERROR_NOFREEFILEHANDLE)) return Destiny::Value(Destiny::ERROR_NOFREEFILEHANDLE);
					if (check_err("cantresolvepath", Destiny::ERROR_CANTRESOLVEPATH)) return Destiny::Value(Destiny::ERROR_CANTRESOLVEPATH);
					if (check_err("nopermission", Destiny::ERROR_NOPERMISSION)) return Destiny::Value(Destiny::ERROR_NOPERMISSION);
					if (check_err("cantopenfile", Destiny::ERROR_CANTOPENFILE)) return Destiny::Value(Destiny::ERROR_CANTOPENFILE);
					if (check_err("filenotopen", Destiny::ERROR_FILENOTOPEN)) return Destiny::Value(Destiny::ERROR_FILENOTOPEN);
					if (check_err("cantaccessfile", Destiny::ERROR_CANTACCESSFILE)) return Destiny::Value(Destiny::ERROR_CANTACCESSFILE);
					if (check_err("cantcreatedir", Destiny::ERROR_CANTCREATEDIR)) return Destiny::Value(Destiny::ERROR_CANTCREATEDIR);
					if (check_err("cantremovedir", Destiny::ERROR_CANTREMOVEDIR)) return Destiny::Value(Destiny::ERROR_CANTREMOVEDIR);
					if (check_err("cantrenamefile", Destiny::ERROR_CANTRENAMEFILE)) return Destiny::Value(Destiny::ERROR_CANTRENAMEFILE);
					if (check_err("cantcopyfile", Destiny::ERROR_CANTCOPYFILE)) return Destiny::Value(Destiny::ERROR_CANTCOPYFILE);
					if (check_err("cantdeletefile", Destiny::ERROR_CANTDELETEFILE)) return Destiny::Value(Destiny::ERROR_CANTDELETEFILE);
					if (check_err("cantreadattributes", Destiny::ERROR_CANTREADATTRIBUTES)) return Destiny::Value(Destiny::ERROR_CANTREADATTRIBUTES);
					if (check_err("cantwriteattributes", Destiny::ERROR_CANTWRITEATTRIBUTES)) return Destiny::Value(Destiny::ERROR_CANTWRITEATTRIBUTES);
					if (check_err("searchstillopen", Destiny::ERROR_SEARCHSTILLOPEN)) return Destiny::Value(Destiny::ERROR_SEARCHSTILLOPEN);
					if (check_err("cantstartsearch", Destiny::ERROR_CANTSTARTSEARCH)) return Destiny::Value(Destiny::ERROR_CANTSTARTSEARCH);
					if (check_err("nosearchstarted", Destiny::ERROR_NOSEARCHSTARTED)) return Destiny::Value(Destiny::ERROR_NOSEARCHSTARTED);
					if (check_err("protected", Destiny::ERROR_PROTECTED)) return Destiny::Value(Destiny::ERROR_PROTECTED);
					if (check_err("cantexecutefile", Destiny::ERROR_CANTEXECUTEFILE)) return Destiny::Value(Destiny::ERROR_CANTEXECUTEFILE);
					if (check_err("notenoughparameters", Destiny::ERROR_NOTENOUGHPARAMETERS)) return Destiny::Value(Destiny::ERROR_NOTENOUGHPARAMETERS);
					if (check_err("notcomparable", Destiny::ERROR_NOTCOMPARABLE)) return Destiny::Value(Destiny::ERROR_NOTCOMPARABLE);
					if (check_err("invalidsign", Destiny::ERROR_INVALIDSIGN)) return Destiny::Value(Destiny::ERROR_INVALIDSIGN);
					if (check_err("setnotallowedhere", Destiny::ERROR_SETNOTALLOWEDHERE)) return Destiny::Value(Destiny::ERROR_SETNOTALLOWEDHERE);
					if (check_err("missingendif", Destiny::ERROR_MISSINGENDIF)) return Destiny::Value(Destiny::ERROR_MISSINGENDIF);
					if (check_err("missingloop", Destiny::ERROR_MISSINGLOOP)) return Destiny::Value(Destiny::ERROR_MISSINGLOOP);
					if (check_err("missingcondition", Destiny::ERROR_MISSINGCONDITION)) return Destiny::Value(Destiny::ERROR_MISSINGCONDITION);
					if (check_err("missingnext", Destiny::ERROR_MISSINGNEXT)) return Destiny::Value(Destiny::ERROR_MISSINGNEXT);
					if (check_err("missingcase", Destiny::ERROR_MISSINGCASE)) return Destiny::Value(Destiny::ERROR_MISSINGCASE);
					if (check_err("missingendswitch", Destiny::ERROR_MISSINGENDSWITCH)) return Destiny::Value(Destiny::ERROR_MISSINGENDSWITCH);
					if (check_err("breaknotallowedhere", Destiny::ERROR_BREAKNOTALLOWEDHERE)) return Destiny::Value(Destiny::ERROR_BREAKNOTALLOWEDHERE);
					if (check_err("continuenotallowedhere", Destiny::ERROR_CONTINUENOTALLOWEDHERE)) return Destiny::Value(Destiny::ERROR_CONTINUENOTALLOWEDHERE);
					if (check_err("invalidhandle", Destiny::ERROR_INVALIDHANDLE)) return Destiny::Value(Destiny::ERROR_INVALIDHANDLE);
					if (check_err("operatorexpected", Destiny::ERROR_OPERATOREXPECTED)) return Destiny::Value(Destiny::ERROR_OPERATOREXPECTED);
					if (check_err("cantaccesssaveslot", Destiny::ERROR_CANTACCESSSAVESLOT)) return Destiny::Value(Destiny::ERROR_CANTACCESSSAVESLOT);
					if (check_err("exception", Destiny::ERROR_EXCEPTION)) return Destiny::Value(Destiny::ERROR_EXCEPTION);
					if (check_err("invalidloopoperationlevel", Destiny::ERROR_INVALIDLOOPOPERATIONLEVEL)) return Destiny::Value(Destiny::ERROR_INVALIDLOOPOPERATIONLEVEL);
					if (check_err("continuedoesntpointtoloop", Destiny::ERROR_CONTINUEDOESNTPOINTTOLOOP)) return Destiny::Value(Destiny::ERROR_CONTINUEDOESNTPOINTTOLOOP);
					if (check_err("wronggameversion", Destiny::ERROR_WRONGGAMEVERSION)) return Destiny::Value(Destiny::ERROR_WRONGGAMEVERSION);
				}

				auto it = _vars.find(name);
				if (it != _vars.end()) {
					return it->second;
				}
				return Destiny::Value();
			}

			if (Match(TokenType::OpenParen)) {
				Destiny::Value v = EvaluateExpression();
				if (!Match(TokenType::CloseParen)) {
					_host.RecordError(Destiny::ERROR_SYNTAX);
				}
				return v;
			}

			_host.RecordError(Destiny::ERROR_NOVALUE);
			Advance();
			return Destiny::Value();
		}

		Destiny::Value GetProperty(const std::string& obj, const std::string& member, LValue* out_prop_lval = nullptr) {
			auto mark_readonly = [&]() {
				if (out_prop_lval) {
					out_prop_lval->kind = LValue::Kind::ReadOnly;
				}
			};

			if (obj == "destiny") {
				if (member == "versionmajor" || member == "dllversionmajor") { mark_readonly(); return Destiny::Value(_host.GetDllVersion().ver_major); }
				if (member == "versionminor" || member == "dllversionminor") { mark_readonly(); return Destiny::Value(_host.GetDllVersion().ver_minor); }
				if (member == "language") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::DestinyLanguage;
					}
					return Destiny::Value(_host.EffectiveLanguage());
				}
			}

			if (obj == "destiny.debugger.output") {
				if (member == "text") {
					mark_readonly();
					return Destiny::Value(_host.GetDebuggerOutput());
				}
			}

			if (obj == "convert") {
				if (member == "decimalcomma") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::ConvertDecimalComma;
					}
					return Destiny::Value(_host.EffectiveDecimalComma());
				}
			}

			if (obj == "game") {
				mark_readonly();
				if (member == "rm2000" || member == "rm2k") return Destiny::Value(!_host.IsRm2k3());
				if (member == "rm2003" || member == "rm2k3") return Destiny::Value(_host.IsRm2k3());
			}

			if (obj == "d") {
				if (member == "count" || member == "length") {
					mark_readonly();
					const auto& d = _host.GetDwords();
					return Destiny::Value(d.size() > 1 ? static_cast<int64_t>(d.size() - 1) : 0);
				}
			}
			if (obj == "f") {
				if (member == "count" || member == "length") {
					mark_readonly();
					const auto& f = _host.GetFloats();
					return Destiny::Value(f.size() > 1 ? static_cast<int64_t>(f.size() - 1) : 0);
				}
			}
			if (obj == "a") {
				if (member == "count" || member == "length") {
					mark_readonly();
					const auto& s = _host.GetStrings();
					return Destiny::Value(s.size() > 1 ? static_cast<int64_t>(s.size() - 1) : 0);
				}
			}
			if (obj == "v") {
				if (member == "count" || member == "length") {
					mark_readonly();
					return Destiny::Value(static_cast<int64_t>(std::max<size_t>(lcf::Data::variables.size(), Main_Data::game_variables->GetSize())));
				}
			}
			if (obj == "s") {
				if (member == "count" || member == "length") {
					mark_readonly();
					return Destiny::Value(static_cast<int64_t>(std::max<size_t>(lcf::Data::switches.size(), Main_Data::game_switches->GetSize())));
				}
			}

			if (obj == "file") {
				if (member == "count") { mark_readonly(); return Destiny::Value(32); }
			}
			if (obj == "directory") {
				if (member == "findlevel") { mark_readonly(); return Destiny::Value(_host.GetSearchDepth()); }
			}
			if (obj == "error") {
				if (member == "count") { mark_readonly(); return Destiny::Value(Destiny::MAX_ERROR_COUNT); }
			}
			if (obj == "client") {
				if (member == "count") {
					mark_readonly();
					return Destiny::Value(static_cast<int64_t>(std::max<size_t>(32, _host.GetSockets().size())));
				}
			}
			if (obj == "mapevent" || obj == "event") {
				if (member == "count") {
					mark_readonly();
					return Destiny::Value(static_cast<int64_t>(Game_Map::GetEvents().size()));
				}
			}
			if (obj == "picture") {
				if (member == "count") {
					mark_readonly();
					return Destiny::Value(Main_Data::game_pictures->GetDefaultNumberOfPictures());
				}
			}
			if (obj == "actor") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::actors.size())); }
			}
			if (obj == "item") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::items.size())); }
			}
			if (obj == "skill") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::skills.size())); }
			}
			if (obj == "attribute") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::attributes.size())); }
			}
			if (obj == "condition") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::states.size())); }
			}
			if (obj == "commonevent") {
				if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(lcf::Data::commonevents.size())); }
			}

			if (obj == "map") {
				if (member == "screenx" || member == "screeny") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::MapProp;
						out_prop_lval->prop_name = member;
					}
					int pos = (member == "screenx") ? Game_Map::GetPositionX() : Game_Map::GetPositionY();
					return Destiny::Value(pos / (SCREEN_TILE_SIZE / TILE_SIZE));
				}
				mark_readonly();
				if (member == "id") return Destiny::Value(Game_Map::GetMapId());
				if (member == "width") return Destiny::Value(Game_Map::GetTilesX());
				if (member == "height") return Destiny::Value(Game_Map::GetTilesY());
				if (member == "scrolltype") return Destiny::Value(Game_Map::GetMap().scroll_type);
				if (member == "numberofsaves") return Destiny::Value(Game_Map::GetMapSaveCount());
				if (member == "herox") return Destiny::Value(Main_Data::game_player ? Main_Data::game_player->GetX() : 0);
				if (member == "heroy") return Destiny::Value(Main_Data::game_player ? Main_Data::game_player->GetY() : 0);
				if (member == "chipset") return Destiny::Value(Game_Map::GetChipset());
				if (member == "eventcount") return Destiny::Value(static_cast<int64_t>(Game_Map::GetEvents().size()));
			}

			if (obj == "panorama") {
				if (out_prop_lval && (member == "panx" || member == "panhorizontal" ||
					member == "pany" || member == "panvertical" ||
					member == "scrollspeedx" || member == "scrollspeedhorizontal" ||
					member == "scrollspeedy" || member == "scrollspeedvertical" ||
					member == "scrollposx" || member == "scrollposhorizontal" ||
					member == "scrollposy" || member == "scrollposvertical")) {
					out_prop_lval->kind = LValue::Kind::PanoramaProp;
					out_prop_lval->prop_name = member;
				} else {
					mark_readonly();
				}
				std::string pname = Game_Map::Parallax::GetName();
				if (member == "name") return Destiny::Value(pname);
				if (member == "used") return Destiny::Value(!pname.empty());
				if (member == "width" || member == "height") {
					if (!pname.empty()) {
						BitmapRef bmp = Cache::Panorama(pname);
						if (bmp) {
							return Destiny::Value(member == "width" ? bmp->GetWidth() : bmp->GetHeight());
						}
					}
					return Destiny::Value(0);
				}
				Game_Map::Parallax::Params params = Game_Map::Parallax::GetParams();
				if (member == "scrollposx" || member == "scrollposhorizontal") return Destiny::Value(Game_Map::Parallax::GetX());
				if (member == "scrollposy" || member == "scrollposvertical") return Destiny::Value(Game_Map::Parallax::GetY());
				if (member == "panx" || member == "panhorizontal") return Destiny::Value(params.scroll_horz);
				if (member == "pany" || member == "panvertical") return Destiny::Value(params.scroll_vert);
				if (member == "scrollspeedx" || member == "scrollspeedhorizontal") return Destiny::Value(params.scroll_horz_auto ? params.scroll_horz_speed : 0);
				if (member == "scrollspeedy" || member == "scrollspeedvertical") return Destiny::Value(params.scroll_vert_auto ? params.scroll_vert_speed : 0);
			}

			if (obj == "screen") {
				if (member == "truecolor") { mark_readonly(); return Destiny::Value(true); }
				if (member == "highcolor") { mark_readonly(); return Destiny::Value(false); }
				if (out_prop_lval) {
					out_prop_lval->kind = LValue::Kind::ScreenProp;
					out_prop_lval->prop_name = member;
				}
				if (Main_Data::game_screen) {
					const auto& sdata = Main_Data::game_screen->GetSaveData();
					if (member == "red") return Destiny::Value(static_cast<int>(sdata.tint_finish_red));
					if (member == "green") return Destiny::Value(static_cast<int>(sdata.tint_finish_green));
					if (member == "blue") return Destiny::Value(static_cast<int>(sdata.tint_finish_blue));
					if (member == "chroma" || member == "saturation") return Destiny::Value(static_cast<int>(sdata.tint_finish_sat));
				}
			}

			if (obj == "mouse") {
				if (out_prop_lval && (member == "x" || member == "y")) {
					out_prop_lval->kind = LValue::Kind::MouseProp;
					out_prop_lval->prop_name = member;
				} else {
					mark_readonly();
				}
				Point pos = Input::GetMousePosition();
				if (member == "x") return Destiny::Value(pos.x);
				if (member == "y") return Destiny::Value(pos.y);
				if (member == "left") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_LEFT));
				if (member == "right") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_RIGHT));
				if (member == "middle") return Destiny::Value(Input::IsRawKeyPressed(Input::Keys::MOUSE_MIDDLE));
			}

			if (obj == "faceset") {
				if (member == "aurorasheet") {
					mark_readonly();
					return Destiny::Value(Destiny::FACESET_HANDLE);
				}
				if (out_prop_lval && (member == "position" || member == "flipped" || member == "mirrored")) {
					out_prop_lval->kind = LValue::Kind::FacesetProp;
					out_prop_lval->prop_name = member;
				} else {
					mark_readonly();
				}
				if (member == "position") return Destiny::Value(Main_Data::game_system->IsMessageFaceRightPosition() ? 1 : 0);
				if (member == "flipped" || member == "mirrored") return Destiny::Value(Main_Data::game_system->IsMessageFaceFlipped());
				if (member == "name" || member == "filename" || member == "faceset") return Destiny::Value(ToString(Main_Data::game_system->GetMessageFaceName()));
				if (member == "index" || member == "frame" || member == "faceframe") return Destiny::Value(Main_Data::game_system->GetMessageFaceIndex());
			}

			if (obj == "server") {
				mark_readonly();
				const auto& meta = _host.GetServerMeta();
				if (member == "type") return Destiny::Value(meta.mode);
				if (member == "state") return Destiny::Value(meta.state);
				if (member == "localip") return Destiny::Value(meta.local_ip);
				if (member == "localhost") return Destiny::Value(meta.local_host);
				if (member == "localport") return Destiny::Value(meta.local_port);
			}

			if (obj.rfind("client_", 0) == 0 && obj.find('.') == std::string::npos) {
				int idx = std::atoi(obj.c_str() + 7);
				_host.PumpClientSocket(idx);
				const auto& meta = _host.GetClientMeta(idx);
				mark_readonly();
				if (member == "type") return Destiny::Value(meta.mode);
				if (member == "state") return Destiny::Value(meta.state);
				if (member == "localip") return Destiny::Value(meta.local_ip);
				if (member == "localhost") return Destiny::Value(meta.local_host);
				if (member == "localport") return Destiny::Value(meta.local_port);
				if (member == "remoteip") return Destiny::Value(meta.remote_ip);
				if (member == "remotehost") return Destiny::Value(meta.remote_host);
				if (member == "remoteport") return Destiny::Value(meta.remote_port);
			}

			if (obj.rfind("error_", 0) == 0 && obj.find('.') == std::string::npos) {
				int code = std::atoi(obj.c_str() + 6);
				if (code < 0 || code >= Destiny::MAX_ERROR_COUNT) {
					_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					return Destiny::Value();
				}
				if (member == "enabled") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::ErrorEnabled;
						out_prop_lval->index = code;
					}
					return Destiny::Value(_host.IsErrorEnabled(code));
				}
				mark_readonly();
				if (member == "title") return Destiny::Value(_host.GetErrorTitle(code));
				if (member == "message") return Destiny::Value(_host.GetErrorMessage(code));
			}

			if (obj.rfind("actor_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				auto* actor = Main_Data::game_actors->GetActor(id);
				if (!actor) {
					_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					return Destiny::Value();
				}
				if (member == "id" || member == "maxhp" || member == "maxmp" || member == "maxsp" ||
					member == "attack" || member == "defense" || member == "mind" || member == "spirit" ||
					member == "agility" || member == "maxlevel" || member == "criticalhitchance" ||
					member == "unarmedbattleanimation" || member == "twoswordstyle" || member == "fixedequipment" ||
					member == "controlledbyai" || member == "strongdefense" || member == "useskillname") {
					mark_readonly();
				} else if (out_prop_lval) {
					out_prop_lval->kind = LValue::Kind::ActorProp;
					out_prop_lval->handle = id;
					out_prop_lval->prop_name = member;
				}
				if (member == "id") return Destiny::Value(id);
				if (member == "name") return Destiny::Value(std::string(actor->GetName()));
				if (member == "degree" || member == "title") return Destiny::Value(std::string(actor->GetTitle()));
				if (member == "level") return Destiny::Value(actor->GetLevel());
				if (member == "exp") return Destiny::Value(actor->GetExp());
				if (member == "hp") return Destiny::Value(actor->GetHp());
				if (member == "mp" || member == "sp") return Destiny::Value(actor->GetSp());
				if (member == "maxhp") return Destiny::Value(actor->GetMaxHp());
				if (member == "maxmp" || member == "maxsp") return Destiny::Value(actor->GetMaxSp());
				if (member == "attack") return Destiny::Value(actor->GetAtk());
				if (member == "defense") return Destiny::Value(actor->GetDef());
				if (member == "mind" || member == "spirit") return Destiny::Value(actor->GetSpi());
				if (member == "agility") return Destiny::Value(actor->GetAgi());
				if (member == "maxhpdiff") return Destiny::Value(actor->GetMaxHpMod());
				if (member == "maxmpdiff" || member == "maxspdiff") return Destiny::Value(actor->GetMaxSpMod());
				if (member == "attackdiff") return Destiny::Value(actor->GetAtkMod());
				if (member == "defensediff") return Destiny::Value(actor->GetDefMod());
				if (member == "minddiff" || member == "spiritdiff") return Destiny::Value(actor->GetSpiMod());
				if (member == "agilitydiff") return Destiny::Value(actor->GetAgiMod());
				if (member == "weapon") return Destiny::Value(actor->GetWeaponId());
				if (member == "shield") return Destiny::Value(actor->GetShieldId());
				if (member == "armor") return Destiny::Value(actor->GetArmorId());
				if (member == "helmet") return Destiny::Value(actor->GetHelmetId());
				if (member == "accessory") return Destiny::Value(actor->GetAccessoryId());
				if (member == "faceset") return Destiny::Value(std::string(actor->GetFaceName()));
				if (member == "faceframe") return Destiny::Value(actor->GetFaceIndex());
				if (member == "charset") return Destiny::Value(std::string(actor->GetSpriteName()));
				if (member == "charframe") return Destiny::Value(actor->GetSpriteIndex());
				if (member == "transparency") return Destiny::Value(actor->GetSpriteTransparency());
				if (member == "maxlevel") return Destiny::Value(actor->GetMaxLevel());
				if (member == "criticalhitchance") {
					const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, id);
					return Destiny::Value(db && db->critical_hit ? db->critical_hit_chance : 0);
				}
				if (member == "unarmedbattleanimation") return Destiny::Value(actor->GetUnarmedBattleAnimationId());
				if (member == "twoswordstyle") return Destiny::Value(actor->HasTwoWeapons());
				if (member == "fixedequipment") return Destiny::Value(actor->IsEquipmentFixed(false));
				if (member == "controlledbyai") return Destiny::Value(actor->GetAutoBattle());
				if (member == "strongdefense") return Destiny::Value(actor->HasStrongDefense());
				if (member == "useskillname") return Destiny::Value(std::string(actor->GetSkillName()));
				if (member == "skill" || member == "condition" || member == "conditioneffect" ||
					member == "attributeeffect" || member == "default" || member == "levelattribute") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::None;
						out_prop_lval->handle = id;
					}
					return Destiny::Value(id);
				}
			}

			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".skill") && member == "count") {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				if (auto* actor = Main_Data::game_actors->GetActor(id)) {
					return Destiny::Value(static_cast<int64_t>(actor->GetSkills().size()));
				}
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".condition") && member == "count") {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				if (auto* actor = Main_Data::game_actors->GetActor(id)) {
					return Destiny::Value(static_cast<int64_t>(actor->GetInflictedStates().size()));
				}
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".conditioneffect") && member == "count") {
				mark_readonly();
				return Destiny::Value(static_cast<int64_t>(lcf::Data::states.size()));
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".attributeeffect") && member == "count") {
				mark_readonly();
				return Destiny::Value(static_cast<int64_t>(lcf::Data::attributes.size()));
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".levelattribute") && member == "count") {
				mark_readonly();
				return Destiny::Value(_host.IsRm2k3() ? 100 : 50);
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".default")) {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, id);
				if (db) {
					if (member == "name") return Destiny::Value(ToString(db->name));
					if (member == "degree") return Destiny::Value(ToString(db->title));
					if (member == "charset") return Destiny::Value(ToString(db->character_name));
					if (member == "charframe") return Destiny::Value(db->character_index);
					if (member == "transparency") return Destiny::Value(db->transparent ? 3 : 0);
					if (member == "faceset") return Destiny::Value(ToString(db->face_name));
					if (member == "faceframe") return Destiny::Value(db->face_index);
					if (member == "level") return Destiny::Value(db->initial_level);
					if (member == "weapon") return Destiny::Value(db->initial_equipment.weapon_id);
					if (member == "shield") return Destiny::Value(db->initial_equipment.shield_id);
					if (member == "armor") return Destiny::Value(db->initial_equipment.armor_id);
					if (member == "helmet") return Destiny::Value(db->initial_equipment.helmet_id);
					if (member == "accessory") return Destiny::Value(db->initial_equipment.accessory_id);
				}
			}
			if (obj.rfind("actor_", 0) == 0 && EndsWith(obj, ".levelattribute_lvl")) {
				int id = std::atoi(obj.c_str() + 6);
				int lvl = out_prop_lval ? out_prop_lval->index : 1;
				mark_readonly();
				const auto* db = lcf::ReaderUtil::GetElement(lcf::Data::actors, id);
				int max_lvl = _host.IsRm2k3() ? 100 : 50;
				if (db && lvl >= 1 && lvl <= max_lvl) {
					if (member == "maxhp") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.maxhp, lvl));
					if (member == "maxmp") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.maxsp, lvl));
					if (member == "attack") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.attack, lvl));
					if (member == "defense") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.defense, lvl));
					if (member == "mind") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.spirit, lvl));
					if (member == "agility") return Destiny::Value(*lcf::ReaderUtil::GetElement(db->parameters.agility, lvl));
					if (member == "learnableskill") {
						if (out_prop_lval) {
							out_prop_lval->kind = LValue::Kind::None;
							out_prop_lval->handle = id;
							out_prop_lval->index = lvl;
						}
						return Destiny::Value(lvl);
					}
				}
			}

			if (obj.rfind("item_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id);
				if (it) {
					if (member == "name") return Destiny::Value(ToString(it->name));
					if (member == "description") return Destiny::Value(ToString(it->description));
					if (member == "type") return Destiny::Value(it->type);
					if (member == "cost") return Destiny::Value(it->price);
					if (member == "attack") return Destiny::Value(it->atk_points1);
					if (member == "defense") return Destiny::Value(it->def_points1);
					if (member == "mind") return Destiny::Value(it->spi_points1);
					if (member == "agility") return Destiny::Value(it->agi_points1);
					if (member == "conditionchance") return Destiny::Value(it->state_chance);
					if (member == "numberofuses") return Destiny::Value(it->uses);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".weapon")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "twohanded") return Destiny::Value(it->two_handed);
					if (member == "mpcost") return Destiny::Value(it->sp_cost);
					if (member == "hitchance") return Destiny::Value(it->hit);
					if (member == "criticalhitchance") return Destiny::Value(it->critical_hit);
					if (member == "battleanimation") return Destiny::Value(it->animation_id);
					if (member == "preemptiveattack") return Destiny::Value(it->preemptive);
					if (member == "attacktwice") return Destiny::Value(it->dual_attack);
					if (member == "attackallenemies") return Destiny::Value(it->attack_all);
					if (member == "ignoremonsterevasion") return Destiny::Value(it->ignore_evasion);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".protection")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "preventcriticalhit") return Destiny::Value(it->prevent_critical);
					if (member == "avoidphysicalattack") return Destiny::Value(it->raise_evasion);
					if (member == "halfmp") return Destiny::Value(it->half_sp_cost);
					if (member == "preventterraindamage") return Destiny::Value(it->no_terrain_damage);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".medicine")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "scope") return Destiny::Value(it->entire_party ? 4 : 3);
					if (member == "percentrecoveryhp") return Destiny::Value(it->recover_hp_rate);
					if (member == "pointrecoveryhp") return Destiny::Value(it->recover_hp);
					if (member == "percentrecoverymp") return Destiny::Value(it->recover_sp_rate);
					if (member == "pointrecoverymp") return Destiny::Value(it->recover_sp);
					if (member == "useonfieldonly") return Destiny::Value(it->occasion_field1);
					if (member == "effectiveonlyondeathheroes") return Destiny::Value(it->ko_only);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".material")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "maxhpdiff") return Destiny::Value(it->max_hp_points);
					if (member == "maxmpdiff") return Destiny::Value(it->max_sp_points);
					if (member == "attackdiff") return Destiny::Value(it->atk_points2);
					if (member == "defensediff") return Destiny::Value(it->def_points2);
					if (member == "minddiff") return Destiny::Value(it->spi_points2);
					if (member == "agilitydiff") return Destiny::Value(it->agi_points2);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".scroll")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "showusemessage") return Destiny::Value(it->using_message);
					if (member == "skill") return Destiny::Value(it->skill_id);
				}
			}
			if (obj.rfind("item_", 0) == 0 && EndsWith(obj, ".switch")) {
				int id = std::atoi(obj.c_str() + 5);
				mark_readonly();
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (member == "switch") return Destiny::Value(it->switch_id);
					if (member == "availableonfield") return Destiny::Value(it->occasion_field2);
					if (member == "availableonbattle") return Destiny::Value(it->occasion_battle);
				}
			}

			if (obj.rfind("skill_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				if (const auto* sk = lcf::ReaderUtil::GetElement(lcf::Data::skills, id)) {
					if (member == "name") return Destiny::Value(ToString(sk->name));
					if (member == "description") return Destiny::Value(ToString(sk->description));
					if (member == "usemessage") return Destiny::Value(ToString(sk->using_message1));
					if (member == "usemessage2") return Destiny::Value(ToString(sk->using_message2));
					if (member == "failuremessage") return Destiny::Value(sk->failure_message);
					if (member == "type") return Destiny::Value(sk->type);
					if (member == "mpcost") return Destiny::Value(sk->sp_cost);
					if (member == "sound") return Destiny::Value(ToString(sk->sound_effect.name));
				}
			}
			if (obj.rfind("skill_", 0) == 0 && EndsWith(obj, ".switch")) {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				if (const auto* sk = lcf::ReaderUtil::GetElement(lcf::Data::skills, id)) {
					if (member == "switch") return Destiny::Value(sk->switch_id);
					if (member == "availableonfield") return Destiny::Value(sk->occasion_field);
					if (member == "availableonbattle") return Destiny::Value(sk->occasion_battle);
				}
			}
			if (obj.rfind("skill_", 0) == 0 && EndsWith(obj, ".normal")) {
				int id = std::atoi(obj.c_str() + 6);
				mark_readonly();
				if (const auto* sk = lcf::ReaderUtil::GetElement(lcf::Data::skills, id)) {
					if (member == "scope") return Destiny::Value(sk->scope);
					if (member == "battleanimation") return Destiny::Value(sk->animation_id);
					if (member == "hitchance") return Destiny::Value(sk->physical_rate);
					if (member == "mindchance") return Destiny::Value(sk->magical_rate);
					if (member == "variance") return Destiny::Value(sk->variance);
					if (member == "baseeffect") return Destiny::Value(sk->power);
					if (member == "basesuccessrate") return Destiny::Value(sk->hit);
					if (member == "hp") return Destiny::Value(sk->affect_hp);
					if (member == "mp") return Destiny::Value(sk->affect_sp);
					if (member == "attack") return Destiny::Value(sk->affect_attack);
					if (member == "defense") return Destiny::Value(sk->affect_defense);
					if (member == "mind") return Destiny::Value(sk->affect_spirit);
					if (member == "agility") return Destiny::Value(sk->affect_agility);
					if (member == "absorption") return Destiny::Value(sk->absorb_damage);
					if (member == "ignoredefense") return Destiny::Value(sk->ignore_defense);
					if (member == "changeattributeeffect") return Destiny::Value(sk->affect_attr_defence);
				}
			}

			if (obj.rfind("attribute_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 10);
				mark_readonly();
				if (const auto* attr = lcf::ReaderUtil::GetElement(lcf::Data::attributes, id)) {
					if (member == "name") return Destiny::Value(ToString(attr->name));
					if (member == "type") return Destiny::Value(attr->type);
				}
			}
			if (obj.rfind("attribute_", 0) == 0 && EndsWith(obj, ".rate") && member == "count") {
				mark_readonly();
				return Destiny::Value(5);
			}

			if (obj.rfind("condition_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 10);
				mark_readonly();
				if (const auto* st = lcf::ReaderUtil::GetElement(lcf::Data::states, id)) {
					if (member == "name") return Destiny::Value(ToString(st->name));
					if (member == "type") return Destiny::Value(st->type);
					if (member == "color") return Destiny::Value(st->color);
					if (member == "priority") return Destiny::Value(st->priority);
					if (member == "actionlimitation") return Destiny::Value(st->restriction);
					if (member == "naturalhealingturns") return Destiny::Value(st->hold_turn);
					if (member == "naturalhealingchance") return Destiny::Value(st->auto_release_prob);
					if (member == "shockhealingchance") return Destiny::Value(st->release_by_damage);
					if (member == "halfattack") return Destiny::Value(st->affect_attack);
					if (member == "halfdefense") return Destiny::Value(st->affect_defense);
					if (member == "halfmind") return Destiny::Value(st->affect_spirit);
					if (member == "halfagility") return Destiny::Value(st->affect_agility);
					if (member == "hitratechange") return Destiny::Value(st->reduce_hit_ratio);
					if (member == "hitchancelimitation") return Destiny::Value(st->avoid_attacks ? 1 : 0);
					if (member == "mindchancelimitation") return Destiny::Value(st->reflect_magic ? 1 : 0);
					if (member == "allystatemessage") return Destiny::Value(ToString(st->message_actor));
					if (member == "enemystatemessage") return Destiny::Value(ToString(st->message_enemy));
					if (member == "alreadyinstatemessage") return Destiny::Value(ToString(st->message_already));
					if (member == "stillinstatemessage") return Destiny::Value(ToString(st->message_affected));
					if (member == "recoverystatemessage") return Destiny::Value(ToString(st->message_recovery));
					if (member == "percentdownperturnhp") return Destiny::Value(st->hp_change_max);
					if (member == "pointdownperturnhp") return Destiny::Value(st->hp_change_val);
					if (member == "stepsdownhp") return Destiny::Value(st->hp_change_map_steps);
					if (member == "pointdownperstephp") return Destiny::Value(st->hp_change_map_val);
					if (member == "percentdownperturnmp") return Destiny::Value(st->sp_change_max);
					if (member == "pointdownperturnmp") return Destiny::Value(st->sp_change_val);
					if (member == "stepsdownmp") return Destiny::Value(st->sp_change_map_steps);
					if (member == "pointdownperstepmp") return Destiny::Value(st->sp_change_map_val);
				}
			}
			if (obj.rfind("condition_", 0) == 0 && EndsWith(obj, ".chance") && member == "count") {
				mark_readonly();
				return Destiny::Value(5);
			}

			if (obj.rfind("commonevent_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 12);
				mark_readonly();
				if (const auto* ce = lcf::ReaderUtil::GetElement(lcf::Data::commonevents, id)) {
					if (member == "id") return Destiny::Value(ce->ID);
					if (member == "name") return Destiny::Value(ToString(ce->name));
					if (member == "callmode") return Destiny::Value(ce->trigger);
					if (member == "switch") return Destiny::Value(ce->switch_flag ? ce->switch_id : 0);
				}
			}

			if (obj == "time") {
				mark_readonly();
				auto now = std::chrono::system_clock::now();
				std::time_t t = std::chrono::system_clock::to_time_t(now);
				std::tm tm_val{};
#ifdef _WIN32
				localtime_s(&tm_val, &t);
#else
				localtime_r(&t, &tm_val);
#endif
				if (member == "weekday") return Destiny::Value(tm_val.tm_wday);
				if (member == "day") return Destiny::Value(tm_val.tm_mday);
				if (member == "month") return Destiny::Value(tm_val.tm_mon + 1);
				if (member == "year") return Destiny::Value(tm_val.tm_year + 1900);
				if (member == "hour") return Destiny::Value(tm_val.tm_hour);
				if (member == "minute") return Destiny::Value(tm_val.tm_min);
				if (member == "second") return Destiny::Value(tm_val.tm_sec);
				if (member == "millisecond") {
					auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
					return Destiny::Value(static_cast<int64_t>(ms % 1000));
				}
				if (member == "tick") {
					static const auto kStart = std::chrono::steady_clock::now();
					auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
						std::chrono::steady_clock::now() - kStart).count();
					return Destiny::Value(static_cast<int64_t>(ms));
				}
			}

			if (obj.rfind("event_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				if (id <= 0) {
					id = ResolveThisEventId();
				}
				if (member == "id") { mark_readonly(); return Destiny::Value(id); }
				if (member == "aurorasheet") { mark_readonly(); return Destiny::Value(10000 + id); }
				if (member == "name") {
					mark_readonly();
					if (id == Destiny::HERO_HANDLE) {
						auto* actor = Main_Data::game_party->GetActor(0);
						return Destiny::Value(actor ? std::string(actor->GetName()) : "");
					}
					auto* ev = Game_Map::GetEvent(id);
					return Destiny::Value(ev ? std::string(ev->GetName()) : "");
				}
				if (member == "moveroute") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::None;
						out_prop_lval->handle = id;
					}
					return Destiny::Value(id);
				}

				if (out_prop_lval && member != "mapid" && member != "screenx" && member != "screeny" && member != "visible") {
					out_prop_lval->kind = LValue::Kind::EventProp;
					out_prop_lval->handle = id;
					out_prop_lval->prop_name = member;
				} else {
					mark_readonly();
				}

				Game_Character* ch = ResolveCharacterFromHandle(10000 + id);
				if (ch) {
					if (member == "exists") return Destiny::Value(ch->IsActive());
					if (member == "mapid") return Destiny::Value(ch->GetMapId());
					if (member == "x") return Destiny::Value(ch->GetX());
					if (member == "y") return Destiny::Value(ch->GetY());
					if (member == "screenx") return Destiny::Value(ch->GetScreenX());
					if (member == "screeny") return Destiny::Value(ch->GetScreenY());
					if (member == "dir1" || member == "dirmove" || member == "direction") return Destiny::Value(ch->GetDirection());
					if (member == "dir2" || member == "dirlook" || member == "facing") return Destiny::Value(ch->GetFacing());
					if (member == "dirflags") return Destiny::Value((ch->GetDirection() & 0xFF) | ((ch->GetFacing() & 0xFF) << 8));
					if (member == "frame") return Destiny::Value(ch->GetAnimFrame());
					if (member == "framesimple") return Destiny::Value(ch->GetAnimFrame() == 3 ? 1 : ch->GetAnimFrame());
					if (member == "offset") return Destiny::Value(ch->GetRemainingStep());
					if (member == "charset") return Destiny::Value(ToString(ch->GetSpriteName()));
					if (member == "charframe") return Destiny::Value(ch->GetSpriteIndex());
					if (member == "frequency") return Destiny::Value(ch->GetMoveFrequency());
					if (member == "speed" || member == "movespeed") return Destiny::Value(ch->GetMoveSpeed());
					if (member == "transparency") return Destiny::Value(ch->GetTransparency());
					if (member == "fixdir") return Destiny::Value(ch->IsFacingLocked());
					if (member == "phasing") return Destiny::Value(ch->GetThrough());
					if (member == "stopanimation") return Destiny::Value(ch->IsAnimPaused());
					if (member == "jumptime") return Destiny::Value(ch->GetRemainingStep());
					if (member == "visible") return Destiny::Value(ch->IsVisible());
				}
			}

			if (obj.rfind("event_", 0) == 0 && EndsWith(obj, ".moveroute")) {
				int id = std::atoi(obj.c_str() + 6);
				Game_Character* ch = ResolveCharacterFromHandle(10000 + id);
				if (ch) {
					if (member == "count") { mark_readonly(); return Destiny::Value(static_cast<int64_t>(ch->GetMoveRoute().move_commands.size())); }
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::EventProp;
						out_prop_lval->handle = id;
						out_prop_lval->prop_name = "moveroute." + member;
					}
					if (member == "repeat") return Destiny::Value(ch->GetMoveRoute().repeat);
					if (member == "ignoreifcantmove") return Destiny::Value(ch->GetMoveRoute().skippable);
					if (member == "active") return Destiny::Value(ch->IsMoveRouteOverwritten());
					if (member == "currentindex") return Destiny::Value(ch->IsMoveRouteOverwritten() ? ch->GetMoveRouteIndex() - 1 : -1);
				}
			}

			if (obj.rfind("event_", 0) == 0 && EndsWith(obj, ".moveroute_cmd")) {
				int id = std::atoi(obj.c_str() + 6);
				int cmd_idx = out_prop_lval ? out_prop_lval->index : 0;
				Game_Character* ch = ResolveCharacterFromHandle(10000 + id);
				if (ch) {
					const auto& cmds = ch->GetMoveRoute().move_commands;
					if (cmd_idx >= 0 && static_cast<size_t>(cmd_idx) < cmds.size()) {
						if (out_prop_lval) {
							out_prop_lval->kind = LValue::Kind::EventProp;
							out_prop_lval->handle = id;
							out_prop_lval->index = cmd_idx;
							out_prop_lval->prop_name = "moveroute_cmd." + member;
						}
						const auto& cmd = cmds[cmd_idx];
						if (member == "command") return Destiny::Value(cmd.command_id);
						if (member == "switch") return Destiny::Value(cmd.parameter_a);
						if (member == "charset") return Destiny::Value(ToString(cmd.parameter_string));
						if (member == "charframe") return Destiny::Value(cmd.parameter_a);
						if (member == "sound") return Destiny::Value(ToString(cmd.parameter_string));
						if (member == "volume") return Destiny::Value(cmd.parameter_a);
						if (member == "tempo") return Destiny::Value(cmd.parameter_b);
						if (member == "panpot") return Destiny::Value(cmd.parameter_c);
					} else {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					}
				}
			}

			if (obj.rfind("picture_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 8);
				if (member == "aurorasheet") {
					mark_readonly();
					return Destiny::Value(id);
				}
				if (id > 0) {
					if (member == "filename" || member == "width" || member == "height" || member == "exists" || member == "visible") {
						mark_readonly();
					} else if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::PictureProp;
						out_prop_lval->handle = id;
						out_prop_lval->prop_name = member;
					}
					if (auto* pic = Main_Data::game_pictures->GetPicturePtr(id)) {
						if (member == "filename") return Destiny::Value(ToString(pic->data.name));
						if (member == "x") return Destiny::Value(pic->data.finish_x);
						if (member == "y") return Destiny::Value(pic->data.finish_y);
						if (member == "mapx") return Destiny::Value(pic->data.start_x);
						if (member == "mapy") return Destiny::Value(pic->data.start_y);
						if (member == "movex") return Destiny::Value(pic->data.current_x);
						if (member == "movey") return Destiny::Value(pic->data.current_y);
						if (member == "mapmove") return Destiny::Value(pic->data.fixed_to_map);
						if (member == "usemaskcolor") return Destiny::Value(pic->data.use_transparent_color);
						if (member == "magnify" || member == "zoom" || member == "magnification") return Destiny::Value(pic->data.current_magnify);
						if (member == "transparency" || member == "toptrans") return Destiny::Value(pic->data.current_top_trans);
						if (member == "red") return Destiny::Value(pic->data.current_red);
						if (member == "green") return Destiny::Value(pic->data.current_green);
						if (member == "blue") return Destiny::Value(pic->data.current_blue);
						if (member == "saturation" || member == "chroma") return Destiny::Value(pic->data.current_sat);
						if (member == "angle" || member == "rotation") return Destiny::Value(pic->data.current_rotation);
						if (member == "exists" || member == "visible") return Destiny::Value(pic->Exists());
						if (member == "width") {
							if (auto* sheet = _host.GetSheet(id)) return Destiny::Value(sheet->width);
							if (pic->sprite) return Destiny::Value(pic->sprite->GetWidth());
							if (auto* sheet = _host.GetOrCreateSheet(id)) return Destiny::Value(sheet->width);
						}
						if (member == "height") {
							if (auto* sheet = _host.GetSheet(id)) return Destiny::Value(sheet->height);
							if (pic->sprite) return Destiny::Value(pic->sprite->GetHeight());
							if (auto* sheet = _host.GetOrCreateSheet(id)) return Destiny::Value(sheet->height);
						}
						if (member == "action") return Destiny::Value(pic->data.effect_mode);
						if (member == "actionstrength") return Destiny::Value(pic->data.current_effect_power);
						if (member == "actionvalue") {
							return Destiny::Value(pic->data.effect_mode == lcf::rpg::SavePicture::Effect_wave
								? pic->data.current_waver
								: pic->data.current_rotation);
						}
					} else {
						if (member == "filename") return Destiny::Value("");
						if (member == "mapmove" || member == "usemaskcolor" || member == "exists" || member == "visible") {
							return Destiny::Value(false);
						}
						return Destiny::Value(0);
					}
				}
			}

			if (EndsWith(obj, ".aurorasheet")) {
				int handle = ResolveAuroraHandle(obj);
				if (member == "transparent" || member == "usemaskcolor") {
					if (out_prop_lval) {
						out_prop_lval->kind = LValue::Kind::AuroraTransparent;
						out_prop_lval->handle = handle;
					}
					if (auto* sheet = _host.GetSheet(handle)) return Destiny::Value(sheet->transparent);
					return Destiny::Value(true);
				}
				mark_readonly();
				if (member == "handle") return Destiny::Value(handle);
				if (auto* sheet = _host.GetOrCreateSheet(handle)) {
					if (member == "width") return Destiny::Value(sheet->width);
					if (member == "height") return Destiny::Value(sheet->height);
				}
			}

			if (obj == "math") {
				mark_readonly();
				if (member == "pi") return Destiny::Value(kPi);
				if (member == "e") return Destiny::Value(kE);
				if (member == "randseed") return Destiny::Value(0);
			}

			return Destiny::Value();
		}

		Destiny::Value CallMethod(
			const std::string& obj,
			const std::string& method,
			const std::vector<Destiny::Value>& args,
			const std::vector<int>& arg_bytes,
			int handle = 0,
			int index = 0
		) {
			(void)index;

			// Convenience debug output
			if (obj == "debug" && method == "write") {
				std::string msg;
				for (size_t i = 0; i < args.size(); ++i) {
					if (i > 0) msg += " ";
					msg += args[i].ToString();
				}
				Output::Debug("[Destiny Debug]: {}", SanitizeToUtf8(msg));
				return Destiny::Value();
			}

			// Destiny global object
			if (obj == "destiny") {
				if (method == "save") {
					if (args.empty()) { _host.RecordError(Destiny::ERROR_NOTENOUGHPARAMETERS); return Destiny::Value(); }
					std::string mask = args.size() >= 2 ? args[1].ToString() : "";
					SaveDestinyData(_host, static_cast<int>(args[0].ToInt()), mask);
					return Destiny::Value();
				}
				if (method == "load") {
					if (args.empty()) { _host.RecordError(Destiny::ERROR_NOTENOUGHPARAMETERS); return Destiny::Value(); }
					LoadDestinyData(_host, static_cast<int>(args[0].ToInt()));
					return Destiny::Value();
				}
				if (method == "implemented") {
					if (args.empty()) {
						_host.RecordError(Destiny::ERROR_NOTENOUGHPARAMETERS);
						return Destiny::Value(false);
					}
					std::string q = Utils::LowerCase(args[0].ToString());
					static constexpr const char* kObjects[] = {
						"destiny", "errors", "error", "logic", "math", "string",
						"convert", "time", "keyboard", "mouse", "game", "map",
						"panorama", "screen", "faceset", "picture", "event",
						"mapevent", "actor", "item", "skill", "attribute",
						"condition", "commonevent", "file", "directory",
						"server", "client", "command", "aurorasheet", "messagelink"
					};
					for (const char* name : kObjects) {
						if (q == name) {
							return Destiny::Value(true);
						}
					}
					return Destiny::Value(false);
				}
			}

			if (obj == "destiny.debugger") {
				if (method == "open") {
					Output::Debug("[Destiny] Debugger.Open() requested");
					return Destiny::Value();
				}
			}

			if (obj == "destiny.debugger.output") {
				if (method == "print" && !args.empty()) {
					_host.AppendDebuggerOutput(SanitizeToUtf8(args[0].ToString()));
					return Destiny::Value();
				}
				if (method == "clear") {
					_host.ClearDebuggerOutput();
					return Destiny::Value();
				}
				if (method == "show") {
					Output::Debug("[Destiny Output]:\n{}", SanitizeToUtf8(_host.GetDebuggerOutput()));
					return Destiny::Value();
				}
			}

			// Errors & Error[] objects
			if (obj == "errors") {
				if (method == "disable") { _host.SetErrorsDisabled(true); return Destiny::Value(); }
				if (method == "enable")  { _host.SetErrorsDisabled(false); return Destiny::Value(); }
				if (method == "resume")  { _host.SetResumeOnError(true); return Destiny::Value(); }
				if (method == "halt")    { _host.SetResumeOnError(false); return Destiny::Value(); }
				if (method == "catch") {
					int err = _host.GetLastError();
					_host.ClearLastError();
					return Destiny::Value(err);
				}
			}
			if (obj == "error") {
				if (method == "enableall")  { _host.EnableAllErrors(); return Destiny::Value(); }
				if (method == "disableall") { _host.DisableAllErrors(); return Destiny::Value(); }
			}
			if (obj.rfind("error_", 0) == 0 && obj.find('.') == std::string::npos) {
				int code = std::atoi(obj.c_str() + 6);
				if (method == "raise") {
					if (code < 0 || code >= Destiny::MAX_ERROR_COUNT) {
						_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					} else {
						_host.RecordError(code);
					}
					return Destiny::Value();
				}
			}

			// Logic object (fixed Inh truth table: !s1 && s2)
			if (obj == "logic") {
				auto cmp_less = [](const Destiny::Value& a, const Destiny::Value& b) -> bool {
					return (a.IsFloat() || b.IsFloat()) ? (a.ToFloat() < b.ToFloat()) : (a.ToInt() < b.ToInt());
				};
				auto cmp_eq = [](const Destiny::Value& a, const Destiny::Value& b) -> bool {
					if (a.IsString() || b.IsString()) return a.ToString() == b.ToString();
					if (a.IsBool() || b.IsBool()) return a.ToBool() == b.ToBool();
					if (a.IsFloat() || b.IsFloat()) return a.ToFloat() == b.ToFloat();
					return a.ToInt() == b.ToInt();
				};

				if (method == "not" && !args.empty()) return Destiny::Value(!args[0].ToBool());
				if (method == "and" && args.size() >= 2) return Destiny::Value(args[0].ToBool() && args[1].ToBool());
				if (method == "or" && args.size() >= 2) return Destiny::Value(args[0].ToBool() || args[1].ToBool());
				if (method == "xor" && args.size() >= 2) return Destiny::Value(args[0].ToBool() != args[1].ToBool());
				if (method == "xnor" && args.size() >= 2) return Destiny::Value(args[0].ToBool() == args[1].ToBool());
				if (method == "nand" && args.size() >= 2) return Destiny::Value(!(args[0].ToBool() && args[1].ToBool()));
				if (method == "nor" && args.size() >= 2) return Destiny::Value(!(args[0].ToBool() || args[1].ToBool()));
				if (method == "imp" && args.size() >= 2) return Destiny::Value(!args[0].ToBool() || args[1].ToBool());
				if (method == "inh" && args.size() >= 2) return Destiny::Value(!args[0].ToBool() && args[1].ToBool());

				if (method == "and3" && args.size() >= 3) return Destiny::Value(args[0].ToBool() && args[1].ToBool() && args[2].ToBool());
				if (method == "or3" && args.size() >= 3) return Destiny::Value(args[0].ToBool() || args[1].ToBool() || args[2].ToBool());
				if (method == "xor3" && args.size() >= 3) return Destiny::Value((args[0].ToBool() != args[1].ToBool()) != args[2].ToBool());
				if (method == "xnor3" && args.size() >= 3) return Destiny::Value((args[0].ToBool() != args[1].ToBool()) == args[2].ToBool());
				if (method == "nand3" && args.size() >= 3) return Destiny::Value(!(args[0].ToBool() && args[1].ToBool() && args[2].ToBool()));
				if (method == "nor3" && args.size() >= 3) return Destiny::Value(!(args[0].ToBool() || args[1].ToBool() || args[2].ToBool()));

				if (method == "above" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(cmp_less(args[1], args[0]));
				}
				if (method == "aboveequal" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(!cmp_less(args[0], args[1]));
				}
				if (method == "below" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(cmp_less(args[0], args[1]));
				}
				if (method == "belowequal" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(!cmp_less(args[1], args[0]));
				}
				if (method == "equal" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(cmp_eq(args[0], args[1]));
				}
				if (method == "unequal" && args.size() >= 2) {
					if (!AreValuesComparable(args[0], args[1])) { _host.RecordError(Destiny::ERROR_NOTCOMPARABLE); return Destiny::Value(false); }
					return Destiny::Value(!cmp_eq(args[0], args[1]));
				}
				if (method == "if" && args.size() >= 3) return args[0].ToBool() ? args[1] : args[2];
			}

			// 1-based containers ReAlloc / Resize / Count
			if (obj == "d") {
				if (method == "count" || method == "length") {
					const auto& d = _host.GetDwords();
					return Destiny::Value(d.size() > 1 ? static_cast<int64_t>(d.size() - 1) : 0);
				}
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = args[0].ToInt();
					if (sz < 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					_host.GetDwords().resize(static_cast<size_t>(sz) + 1, 0);
					return Destiny::Value();
				}
			}
			if (obj == "f") {
				if (method == "count" || method == "length") {
					const auto& f = _host.GetFloats();
					return Destiny::Value(f.size() > 1 ? static_cast<int64_t>(f.size() - 1) : 0);
				}
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = args[0].ToInt();
					if (sz < 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					_host.GetFloats().resize(static_cast<size_t>(sz) + 1, 0.0);
					return Destiny::Value();
				}
			}
			if (obj == "a") {
				if (method == "count" || method == "length") {
					const auto& s = _host.GetStrings();
					return Destiny::Value(s.size() > 1 ? static_cast<int64_t>(s.size() - 1) : 0);
				}
				if ((method == "realloc" || method == "resize") && !args.empty()) {
					int64_t sz = args[0].ToInt();
					if (sz < 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					_host.GetStrings().resize(static_cast<size_t>(sz) + 1);
					return Destiny::Value();
				}
			}

			// File global & File[idx] I/O
			if (obj == "file") {
				if (_host.IsProtected()) {
					_host.RecordError(Destiny::ERROR_PROTECTED);
					return Destiny::Value();
				}
				if (method == "closeall") {
					_host.CloseAllFiles();
					return Destiny::Value();
				}
				if (method == "nextfree") {
					int start = args.empty() ? 0 : static_cast<int>(args[0].ToInt());
					for (int i = std::max(0, start); i < 1024; ++i) {
						auto* fs = _host.GetFile(i);
						if (fs && !fs->is_open) return Destiny::Value(i);
					}
					_host.RecordError(Destiny::ERROR_NOFREEFILEHANDLE);
					return Destiny::Value(-1);
				}
				if (method == "realloc") {
					return Destiny::Value();
				}
			}
			if (obj.rfind("file_", 0) == 0 && obj.find('.') == std::string::npos) {
				if (_host.IsProtected()) {
					_host.RecordError(Destiny::ERROR_PROTECTED);
					return Destiny::Value();
				}
				int idx = std::atoi(obj.c_str() + 5);
				auto* fs = _host.GetFile(idx);
				if (!fs) return Destiny::Value();

				if (method == "open") {
					if (args.size() < 2) { _host.RecordError(Destiny::ERROR_NOTENOUGHPARAMETERS); return Destiny::Value(false); }
					if (fs->is_open) { _host.RecordError(Destiny::ERROR_NOFREEFILEHANDLE); return Destiny::Value(false); }
					std::string filename = FileFinder::MakeCanonical(Utils::ReplaceAll(args[0].ToString(), "\\", "/"), 1);
					int mode = static_cast<int>(args[1].ToInt());
					if ((mode & (Destiny::FILE_READ | Destiny::FILE_WRITE)) == 0 || mode > 7) {
						_host.RecordError(Destiny::ERROR_VALUE);
						return Destiny::Value(false);
					}
					*fs = Destiny::FileState{};
					fs->filename = filename;
					fs->can_read = (mode & Destiny::FILE_READ) != 0;
					fs->can_write = (mode & Destiny::FILE_WRITE) != 0;
					bool is_append = (mode & 4) != 0;

					if (fs->can_read || is_append) {
						auto in = FileFinder::Save().OpenInputStream(filename);
						if (!in) in = FileFinder::Game().OpenFile(filename);
						if (in) {
							fs->buffer = Utils::ReadStream(in);
						} else if (!fs->can_write) {
							_host.RecordError(Destiny::ERROR_CANTOPENFILE);
							return Destiny::Value(false);
						}
					}
					fs->pointer = is_append ? fs->buffer.size() : 0;
					fs->is_open = true;
					return Destiny::Value(true);
				}
				if (method == "close") {
					if (fs->is_open) {
						_host.FlushFile(*fs);
						*fs = Destiny::FileState{};
					}
					return Destiny::Value();
				}
				if (method == "length") {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(0); }
					return Destiny::Value(static_cast<int64_t>(fs->buffer.size()));
				}
				if (method == "getfilepointer") {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(0); }
					return Destiny::Value(static_cast<int64_t>(fs->pointer));
				}
				if (method == "setfilepointer" && !args.empty()) {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(); }
					int64_t offset = args[0].ToInt();
					int base = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0;
					int64_t new_pos = 0;
					if (base == 0) new_pos = offset;
					else if (base == 1) new_pos = static_cast<int64_t>(fs->pointer) + offset;
					else if (base == 2) new_pos = static_cast<int64_t>(fs->buffer.size()) + offset;
					else { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					if (new_pos < 0) new_pos = 0;
					fs->pointer = static_cast<size_t>(new_pos);
					return Destiny::Value();
				}
				if (method == "truncate") {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(); }
					if (!fs->can_write) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(); }
					fs->buffer.resize(fs->pointer);
					fs->dirty = true;
					_host.FlushFile(*fs);
					return Destiny::Value();
				}
				if (method == "writerawdata" && !args.empty()) {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(0); }
					if (!fs->can_write) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(0); }
					const Destiny::Value& val = args[0];
					int explicit_size = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0;
					int hint_bytes = !arg_bytes.empty() ? arg_bytes[0] : 4;

					std::vector<uint8_t> bytes;
					if (val.IsString()) {
						std::string str = val.ToString();
						size_t len = explicit_size > 0 ? std::min(str.size(), static_cast<size_t>(explicit_size)) : str.size();
						bytes.assign(str.begin(), str.begin() + len);
					} else if (val.IsBool()) {
						if (explicit_size > 1) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0); }
						bytes.push_back(val.ToBool() ? 1 : 0);
					} else if (val.IsFloat()) {
						if (explicit_size > 8) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0); }
						double d = val.ToFloat();
						size_t n = explicit_size > 0 ? static_cast<size_t>(explicit_size) : 8;
						bytes.resize(n);
						std::memcpy(bytes.data(), &d, n);
					} else {
						int nbytes = explicit_size > 0 ? explicit_size : hint_bytes;
						uint64_t u = static_cast<uint64_t>(val.ToInt());
						for (int b = 0; b < nbytes; ++b) {
							bytes.push_back(static_cast<uint8_t>((u >> (b * 8)) & 0xFF));
						}
					}

					if (fs->pointer + bytes.size() > fs->buffer.size()) {
						fs->buffer.resize(fs->pointer + bytes.size(), 0);
					}
					if (!bytes.empty()) {
						std::memcpy(fs->buffer.data() + fs->pointer, bytes.data(), bytes.size());
						fs->pointer += bytes.size();
						fs->dirty = true;
					}
					return Destiny::Value(static_cast<int64_t>(bytes.size()));
				}
				if (method == "readrawdata" && !args.empty()) {
					if (!fs->is_open) { _host.RecordError(Destiny::ERROR_FILENOTOPEN); return Destiny::Value(); }
					if (!fs->can_read) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(); }
					int type = static_cast<int>(args[0].ToInt());
					int req_len = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0;
					size_t rem = (fs->pointer < fs->buffer.size()) ? (fs->buffer.size() - fs->pointer) : 0;

					switch (type) {
						case Destiny::TYPE_VARIABLE:
						case Destiny::TYPE_DWORD: {
							size_t n = req_len > 0 ? static_cast<size_t>(req_len) : 4;
							if (n > 4) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0); }
							if (rem < n) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(0); }
							int32_t v = 0;
							std::memcpy(&v, fs->buffer.data() + fs->pointer, n);
							fs->pointer += n;
							return Destiny::Value(static_cast<int64_t>(v));
						}
						case Destiny::TYPE_SWITCH: {
							size_t n = req_len > 0 ? static_cast<size_t>(req_len) : 1;
							if (n > 1) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(false); }
							if (rem < n) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(false); }
							uint8_t b = fs->buffer[fs->pointer++];
							if (b > 1) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(false); }
							return Destiny::Value(b != 0);
						}
						case Destiny::TYPE_DOUBLE: {
							size_t n = req_len > 0 ? static_cast<size_t>(req_len) : 8;
							if (n > 8) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); }
							if (rem < n) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(0.0); }
							double v = 0.0;
							std::memcpy(&v, fs->buffer.data() + fs->pointer, n);
							fs->pointer += n;
							return Destiny::Value(v);
						}
						case Destiny::TYPE_STRING: {
							if (req_len <= 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(""); }
							size_t len = static_cast<size_t>(req_len);
							if (rem < len) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(""); }
							std::string s(reinterpret_cast<const char*>(fs->buffer.data() + fs->pointer), len);
							fs->pointer += len;
							return Destiny::Value(std::move(s));
						}
						case Destiny::TYPE_BYTE: {
							size_t n = req_len > 0 ? static_cast<size_t>(req_len) : 1;
							if (n > 1) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0); }
							if (rem < n) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(0); }
							uint8_t v = fs->buffer[fs->pointer++];
							return Destiny::Value(static_cast<int64_t>(v));
						}
						case Destiny::TYPE_WORD: {
							size_t n = req_len > 0 ? static_cast<size_t>(req_len) : 2;
							if (n > 2) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0); }
							if (rem < n) { _host.RecordError(Destiny::ERROR_CANTACCESSFILE); return Destiny::Value(0); }
							int16_t v = 0;
							std::memcpy(&v, fs->buffer.data() + fs->pointer, n);
							fs->pointer += n;
							return Destiny::Value(static_cast<int64_t>(v));
						}
						default:
							_host.RecordError(Destiny::ERROR_VALUE);
							return Destiny::Value();
					}
				}
			}

			// Directory object (all 10+ methods)
			if (obj == "directory") {
				auto canon = [](const std::string& p) {
					return FileFinder::MakeCanonical(Utils::ReplaceAll(p, "\\", "/"), 1);
				};
				auto check_write_allowed = [&]() -> bool {
					if (_host.IsProtected()) {
						_host.RecordError(Destiny::ERROR_PROTECTED);
						return false;
					}
					return true;
				};
				if (method == "createdir" && !args.empty()) {
					if (!check_write_allowed()) return Destiny::Value();
					if (!FileFinder::Save().MakeDirectory(canon(args[0].ToString()), false)) {
						_host.RecordError(Destiny::ERROR_CANTCREATEDIR);
					}
					return Destiny::Value();
				}
				if (method == "removedir" && !args.empty()) {
					if (!check_write_allowed()) return Destiny::Value();
					if (!FileFinder::Save().RemoveDir(canon(args[0].ToString()))) {
						_host.RecordError(Destiny::ERROR_CANTREMOVEDIR);
					}
					return Destiny::Value();
				}
				if (method == "rename" && args.size() >= 2) {
					if (!check_write_allowed()) return Destiny::Value();
					if (!FileFinder::Save().Rename(canon(args[0].ToString()), canon(args[1].ToString()))) {
						_host.RecordError(Destiny::ERROR_CANTRENAMEFILE);
					}
					return Destiny::Value();
				}
				if (method == "copyfile" && args.size() >= 2) {
					if (!check_write_allowed()) return Destiny::Value();
					std::string src_path = canon(args[0].ToString());
					std::string dst_path = canon(args[1].ToString());
					auto in = FileFinder::Game().OpenFile(src_path);
					if (!in) in = FileFinder::Save().OpenInputStream(src_path);
					if (!in) {
						_host.RecordError(Destiny::ERROR_CANTCOPYFILE);
						return Destiny::Value();
					}
					auto data = Utils::ReadStream(in);
					auto out = FileFinder::OpenWrite(dst_path);
					if (!out) {
						_host.RecordError(Destiny::ERROR_CANTCOPYFILE);
						return Destiny::Value();
					}
					if (!data.empty()) {
						out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
					}
					if (!out.good()) {
						_host.RecordError(Destiny::ERROR_CANTCOPYFILE);
					}
					return Destiny::Value();
				}
				if (method == "deletefile" && !args.empty()) {
					if (!check_write_allowed()) return Destiny::Value();
					if (!FileFinder::Save().RemoveFile(canon(args[0].ToString()))) {
						_host.RecordError(Destiny::ERROR_CANTDELETEFILE);
					}
					return Destiny::Value();
				}
				if (method == "setattributes" && args.size() >= 2) {
					if (!check_write_allowed()) return Destiny::Value();
					std::string p = canon(args[0].ToString());
					int attr = static_cast<int>(args[1].ToInt());
					if (!FileFinder::Save().SetAttributes(p, attr)) {
						_host.RecordError(Destiny::ERROR_CANTWRITEATTRIBUTES);
					} else {
						_host.SetDirAttribute(p, attr);
					}
					return Destiny::Value();
				}
				if (method == "getattributes" && !args.empty()) {
					int attr = _host.GetDirAttribute(args[0].ToString());
					if (attr < 0) {
						_host.RecordError(Destiny::ERROR_CANTREADATTRIBUTES);
					}
					return Destiny::Value(attr);
				}
				if (method == "findfirst" && !args.empty()) {
					std::string norm = canon(args[0].ToString());
					auto [dir, pattern] = FileFinder::GetPathAndFilename(norm);
					std::string pattern_key = lcf::ReaderUtil::Normalize(pattern);
					bool include_dirs = (pattern_key.empty() || pattern_key == "*" || pattern_key == "*.*");

					std::vector<std::string> matches;
					std::unordered_set<std::string> seen;
					if (include_dirs) {
						matches.emplace_back(".");
						matches.emplace_back("..");
						seen.insert(".");
						seen.insert("..");
					}
					auto scan_fs = [&](const FilesystemView& fs) {
						if (auto* entries = fs.ListDirectory(dir)) {
							for (const auto& entry : *entries) {
								bool is_dir = (entry.second.type == DirectoryTree::FileType::Directory);
								bool is_reg = (entry.second.type == DirectoryTree::FileType::Regular);
								if (!is_reg && !(include_dirs && is_dir)) {
									continue;
								}
								if (!seen.insert(entry.first).second) {
									continue;
								}
								if (pattern_key.empty() || pattern_key == "*.*" || pattern_key == "*"
									|| WildcardMatch(pattern_key, entry.first)) {
									std::string full = FileFinder::MakePath(dir, entry.second.name);
									_host.SetDirAttribute(full, is_dir ? 0x10 : 0x20);
									matches.push_back(entry.second.name);
								}
							}
						}
					};
					scan_fs(FileFinder::Save());
					scan_fs(FileFinder::Game());

					size_t sort_start = include_dirs ? 2 : 0;
					if (matches.size() > sort_start) {
						std::sort(matches.begin() + sort_start, matches.end(),
							[](const std::string& a, const std::string& b) {
								return Utils::LowerCase(a) < Utils::LowerCase(b);
							});
					}

					if (matches.empty()) {
						Output::Debug("[Destiny] FindFirst('{}') -> dir='{}', pattern='{}' matched 0 files",
							args[0].ToString(), dir, pattern_key);
					}

					int search_h = _host.CreateSearch(std::move(matches));
					auto* state = _host.GetSearch(search_h);
					return Destiny::Value((state && !state->matches.empty()) ? state->matches[0] : "");
				}
				if (method == "findnext") {
					int search_h = args.empty() ? _host.GetLastSearchHandle() : static_cast<int>(args[0].ToInt());
					auto* state = _host.GetSearch(search_h);
					if (!state) {
						_host.RecordError(Destiny::ERROR_NOSEARCHSTARTED);
						return Destiny::Value("");
					}
					if (state->current_index + 1 < state->matches.size()) {
						return Destiny::Value(state->matches[++state->current_index]);
					}
					return Destiny::Value("");
				}
				if (method == "findclose") {
					int search_h = args.empty() ? _host.GetLastSearchHandle() : static_cast<int>(args[0].ToInt());
					_host.CloseSearch(search_h);
					return Destiny::Value();
				}
				if (method == "findcloseall") {
					_host.CloseAllSearches();
					return Destiny::Value();
				}
			}

			// Server object
			if (obj == "server") {
				if (_host.IsProtected()) {
					_host.RecordError(Destiny::ERROR_PROTECTED);
					return Destiny::Value();
				}
				auto& smeta = _host.GetServerMeta();
				if (method == "listen" && !args.empty()) {
#ifndef EMSCRIPTEN
					EnsureWsaInitialized();
					int cur = _host.GetServerSocket();
					if (cur >= 0) {
						_host.RecordError(Destiny::ERROR_SOCKETSTILLOPEN);
						return Destiny::Value(false);
					}
					int port = static_cast<int>(args[0].ToInt());
					int mode = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : Destiny::SOCKET_DESTINY;
					if (port <= 0 || port > 65535 || mode < 0 || mode > 1) {
						_host.RecordError(Destiny::ERROR_VALUE);
						return Destiny::Value(false);
					}
					int sock = static_cast<int>(socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
					if (sock < 0) {
						smeta.state = Destiny::STATE_ERROR;
						_host.RecordError(Destiny::ERROR_CANTCREATESOCKET);
						return Destiny::Value(false);
					}
					int opt = 1;
					setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));
					sockaddr_in addr{};
					addr.sin_family = AF_INET;
					addr.sin_port = htons(static_cast<uint16_t>(port));
					addr.sin_addr.s_addr = INADDR_ANY;
					if (bind(sock, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) != 0 ||
						listen(sock, 32) != 0) {
						CloseNativeSocket(sock);
						smeta.state = Destiny::STATE_ERROR;
						_host.RecordError(Destiny::ERROR_CANTCREATESOCKET);
						return Destiny::Value(false);
					}
					_host.SetServerSocket(sock);
					smeta.state = Destiny::STATE_LISTENING;
					smeta.mode = mode;
					smeta.local_port = port;
					return Destiny::Value(true);
#else
					smeta.state = Destiny::STATE_ERROR;
					_host.RecordError(Destiny::ERROR_CANTCREATESOCKET);
					return Destiny::Value(false);
#endif
				}
				if (method == "accept") {
#ifndef EMSCRIPTEN
					int srv = _host.GetServerSocket();
					if (srv < 0 || smeta.state != Destiny::STATE_LISTENING) {
						_host.RecordError(Destiny::ERROR_SOCKETNOTOPEN);
						return Destiny::Value(-1);
					}
					int requested_slot = args.empty() ? Destiny::NEXT_FREE_SOCKET : static_cast<int>(args[0].ToInt());
					if (requested_slot < -1 || requested_slot > 1024) {
						_host.RecordError(Destiny::ERROR_VALUE);
						return Destiny::Value(-1);
					}
					fd_set rfds;
					FD_ZERO(&rfds);
					FD_SET(srv, &rfds);
					timeval tv{};
					if (select(srv + 1, &rfds, nullptr, nullptr, &tv) <= 0) {
						return Destiny::Value(-1);
					}
					int slot = requested_slot;
					if (slot == Destiny::NEXT_FREE_SOCKET) {
						auto& sockets = _host.GetSockets();
						slot = -1;
						for (int i = 0; i < 32; ++i) {
							if (static_cast<size_t>(i) >= sockets.size() || sockets[i].hSocket < 0) {
								slot = i;
								break;
							}
						}
						if (slot < 0) {
							_host.RecordError(Destiny::ERROR_NOFREESOCKET);
							return Destiny::Value(-1);
						}
					} else {
						_host.CloseClientSocket(slot);
					}
					sockaddr_in client_addr{};
					socklen_t addr_len = sizeof(client_addr);
					int csock = static_cast<int>(accept(srv, reinterpret_cast<struct sockaddr*>(&client_addr), &addr_len));
					if (csock < 0) {
						_host.RecordError(Destiny::ERROR_SOCKETERROR);
						return Destiny::Value(-1);
					}
					auto* s = _host.EnsureClientSlot(slot);
					s->hSocket = csock;
					s->type = smeta.mode;
					s->buffer.clear();
					s->send_buffer.clear();
					auto& cmeta = _host.GetClientMeta(slot);
					cmeta = Destiny::SocketMeta{};
					cmeta.state = Destiny::STATE_CONNECTED;
					cmeta.mode = smeta.mode;
					cmeta.local_port = smeta.local_port;
					cmeta.remote_port = ntohs(client_addr.sin_port);
					char ipbuf[64] = {};
					inet_ntop(AF_INET, &client_addr.sin_addr, ipbuf, sizeof(ipbuf));
					cmeta.remote_ip = ipbuf;
					cmeta.remote_host = ipbuf;
					return Destiny::Value(slot);
#else
					return Destiny::Value(-1);
#endif
				}
				if (method == "close") {
#ifndef EMSCRIPTEN
					int srv = _host.GetServerSocket();
					CloseNativeSocket(srv);
					_host.SetServerSocket(-1);
#endif
					smeta.state = Destiny::STATE_CLOSED;
					return Destiny::Value();
				}
			}

			// Client global
			if (obj == "client") {
				if (_host.IsProtected()) {
					_host.RecordError(Destiny::ERROR_PROTECTED);
					return Destiny::Value();
				}
				if (method == "closeall") {
					auto& sockets = _host.GetSockets();
					for (int i = 0; i < static_cast<int>(sockets.size()); ++i) {
						_host.CloseClientSocket(i);
					}
					return Destiny::Value();
				}
				if (method == "nextfree") {
					auto& sockets = _host.GetSockets();
					for (int i = 0; i < static_cast<int>(sockets.size()); ++i) {
						if (sockets[i].hSocket < 0) return Destiny::Value(i);
					}
					int idx = static_cast<int>(sockets.size());
					_host.EnsureClientSlot(idx);
					return Destiny::Value(idx);
				}
				if (method == "realloc" && !args.empty()) {
					int sz = static_cast<int>(args[0].ToInt());
					if (sz < 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					auto& sockets = _host.GetSockets();
					for (int i = sz; i < static_cast<int>(sockets.size()); ++i) {
						_host.CloseClientSocket(i);
					}
					sockets.resize(static_cast<size_t>(sz));
					return Destiny::Value();
				}
			}

			// Client[idx] (including .destiny.* and .raw.* namespaces)
			if (obj.rfind("client_", 0) == 0) {
				if (_host.IsProtected()) {
					_host.RecordError(Destiny::ERROR_PROTECTED);
					return Destiny::Value();
				}
				const bool is_client_root = (obj.find('.') == std::string::npos);
				const bool is_client_destiny = EndsWith(obj, ".destiny");
				const bool is_client_raw = EndsWith(obj, ".raw");
				if (!is_client_root && !is_client_destiny && !is_client_raw) {
					return Destiny::Value();
				}

				int idx = std::atoi(obj.c_str() + 7);
				auto* sock = _host.EnsureClientSlot(idx);
				auto& meta = _host.GetClientMeta(idx);
				if (!sock) {
					_host.RecordError(Destiny::ERROR_ARRAYBOUND);
					return Destiny::Value();
				}

				if (is_client_root) {
					if (method == "connect" && args.size() >= 2) {
#ifndef EMSCRIPTEN
						EnsureWsaInitialized();
						if (sock->hSocket >= 0) {
							_host.CloseClientSocket(idx);
						}
						std::string host_name = args[0].ToString();
						int port = static_cast<int>(args[1].ToInt());
						int mode = args.size() >= 3 ? static_cast<int>(args[2].ToInt()) : Destiny::SOCKET_DESTINY;
						int flags = args.size() >= 4 ? static_cast<int>(args[3].ToInt()) : 0;
						if (port <= 0 || port > 65535 || mode < 0 || mode > 1) {
							_host.RecordError(Destiny::ERROR_VALUE);
							return Destiny::Value(false);
						}
						addrinfo hints{};
						hints.ai_family = AF_INET;
						hints.ai_socktype = SOCK_STREAM;
						addrinfo* res = nullptr;
						if (getaddrinfo(host_name.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
							meta.state = Destiny::STATE_ERROR;
							_host.RecordError(Destiny::ERROR_CANTCONNECT);
							return Destiny::Value(false);
						}
						int csock = static_cast<int>(socket(res->ai_family, res->ai_socktype, res->ai_protocol));
						if (csock < 0) {
							freeaddrinfo(res);
							meta.state = Destiny::STATE_ERROR;
							_host.RecordError(Destiny::ERROR_CANTCREATESOCKET);
							return Destiny::Value(false);
						}
						bool non_blocking = (flags & 1) != 0;
						if (non_blocking) {
							SetSocketNonBlocking(csock, true);
						}
						int rc = connect(csock, res->ai_addr, static_cast<int>(res->ai_addrlen));
						if (rc != 0 && !(non_blocking && IsSocketWouldBlock())) {
							CloseNativeSocket(csock);
							freeaddrinfo(res);
							meta.state = Destiny::STATE_ERROR;
							_host.RecordError(Destiny::ERROR_CANTCONNECT);
							return Destiny::Value(false);
						}
						sockaddr_in* sin_remote = reinterpret_cast<sockaddr_in*>(res->ai_addr);
						char ipbuf[64] = {};
						inet_ntop(AF_INET, &sin_remote->sin_addr, ipbuf, sizeof(ipbuf));
						meta.remote_ip = ipbuf;
						meta.remote_host = host_name;
						meta.remote_port = port;
						freeaddrinfo(res);

						sock->hSocket = csock;
						sock->type = mode;
						sock->buffer.clear();
						sock->send_buffer.clear();
						meta.mode = mode;
						meta.non_blocking = non_blocking;
						meta.state = (rc == 0) ? Destiny::STATE_CONNECTED : Destiny::STATE_CONNECTING;
						meta.closed_remotely = false;
						return Destiny::Value(true);
#else
						meta.state = Destiny::STATE_ERROR;
						return Destiny::Value(false);
#endif
					}
					if (method == "close") {
						_host.CloseClientSocket(idx);
						return Destiny::Value();
					}
					if (method == "getrecvlength") {
						_host.PumpClientSocket(idx);
						return Destiny::Value(static_cast<int64_t>(sock->buffer.size()));
					}
				}

				// Official DestinyProtocol ASCII wire format ('V','S','s','D','F','W','B','A')
				if (is_client_root || is_client_destiny) {
					auto check_destiny_sock = [&]() -> bool {
						if (meta.mode != Destiny::SOCKET_DESTINY) { _host.RecordError(Destiny::ERROR_SOCKETTYPE); return false; }
						if (sock->hSocket < 0) { _host.RecordError(Destiny::ERROR_SOCKETNOTOPEN); return false; }
						return true;
					};
					if (method == "sendvariable" && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[9];
						pkt[0] = 'V';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						WriteLE<int32_t>(pkt + 5, static_cast<int32_t>(args[1].ToInt()));
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 9));
					}
					if (method == "sendbyte" && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[6];
						pkt[0] = 'B';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						pkt[5] = args[1].ToByte();
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 6));
					}
					if (method == "sendword" && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[7];
						pkt[0] = 'W';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						WriteLE<int16_t>(pkt + 5, args[1].ToWord());
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 7));
					}
					if (method == "senddword" && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[9];
						pkt[0] = 'D';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						WriteLE<int32_t>(pkt + 5, static_cast<int32_t>(args[1].ToInt()));
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 9));
					}
					if ((method == "senddouble" || method == "sendfloat") && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[13];
						pkt[0] = 'F';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						WriteLE<double>(pkt + 5, args[1].ToFloat());
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 13));
					}
					if ((method == "sendswitch" || method == "sendbool") && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						uint8_t pkt[5];
						pkt[0] = args[1].ToBool() ? 'S' : 's';
						WriteLE<int32_t>(pkt + 1, static_cast<int32_t>(args[0].ToInt()));
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt, 5));
					}
					if (method == "sendstring" && args.size() >= 2) {
						if (!check_destiny_sock()) return Destiny::Value(false);
						std::string val = args[1].ToString();
						if (val.size() > 255) { _host.RecordError(Destiny::ERROR_STRINGTOOLONG); return Destiny::Value(false); }
						uint8_t len = static_cast<uint8_t>(val.size());
						std::vector<uint8_t> pkt(6 + len);
						pkt[0] = 'A';
						WriteLE<int32_t>(pkt.data() + 1, static_cast<int32_t>(args[0].ToInt()));
						pkt[5] = len;
						if (len > 0) std::memcpy(pkt.data() + 6, val.data(), len);
						return Destiny::Value(SendAllToSocket(*sock, meta, pkt.data(), pkt.size()));
					}
					if (method == "getrecvtype") {
						if (!check_destiny_sock()) return Destiny::Value(0);
						_host.PumpClientSocket(idx);
						if (sock->buffer.empty()) return Destiny::Value(0);
						uint8_t cmd = sock->buffer[0];
						size_t sz = sock->buffer.size();
						if (cmd == 'V') return Destiny::Value(sz >= 9 ? Destiny::TYPE_VARIABLE : -Destiny::TYPE_VARIABLE);
						if (cmd == 'S' || cmd == 's') return Destiny::Value(sz >= 5 ? Destiny::TYPE_SWITCH : -Destiny::TYPE_SWITCH);
						if (cmd == 'D') return Destiny::Value(sz >= 9 ? Destiny::TYPE_DWORD : -Destiny::TYPE_DWORD);
						if (cmd == 'F') return Destiny::Value(sz >= 13 ? Destiny::TYPE_DOUBLE : -Destiny::TYPE_DOUBLE);
						if (cmd == 'B') return Destiny::Value(sz >= 6 ? Destiny::TYPE_BYTE : -Destiny::TYPE_BYTE);
						if (cmd == 'W') return Destiny::Value(sz >= 7 ? Destiny::TYPE_WORD : -Destiny::TYPE_WORD);
						if (cmd == 'A') {
							if (sz < 6) return Destiny::Value(-Destiny::TYPE_STRING);
							return Destiny::Value(sz >= static_cast<size_t>(6 + sock->buffer[5]) ? Destiny::TYPE_STRING : -Destiny::TYPE_STRING);
						}
						_host.RecordError(Destiny::ERROR_OOB);
						return Destiny::Value(0);
					}
					if (method == "recvid") {
						if (meta.mode != Destiny::SOCKET_DESTINY) { _host.RecordError(Destiny::ERROR_SOCKETTYPE); return Destiny::Value(0); }
						if (sock->buffer.size() < 5) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
						return Destiny::Value(static_cast<int64_t>(ReadLE<int32_t>(sock->buffer.data() + 1)));
					}
					if (method == "recvvariable" || method == "recvdword") {
						char expected = (method == "recvvariable") ? 'V' : 'D';
						if (sock->buffer.size() < 9 || sock->buffer[0] != expected) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
						int32_t val = ReadLE<int32_t>(sock->buffer.data() + 5);
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 9);
						return Destiny::Value(static_cast<int64_t>(val));
					}
					if (method == "recvbyte") {
						if (sock->buffer.size() < 6 || sock->buffer[0] != 'B') { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
						uint8_t val = sock->buffer[5];
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 6);
						return Destiny::Value(static_cast<int64_t>(val));
					}
					if (method == "recvword") {
						if (sock->buffer.size() < 7 || sock->buffer[0] != 'W') { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
						int16_t val = ReadLE<int16_t>(sock->buffer.data() + 5);
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 7);
						return Destiny::Value(static_cast<int64_t>(val));
					}
					if (method == "recvdouble" || method == "recvfloat") {
						if (sock->buffer.size() < 13 || sock->buffer[0] != 'F') { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0.0); }
						double val = ReadLE<double>(sock->buffer.data() + 5);
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 13);
						return Destiny::Value(val);
					}
					if (method == "recvswitch" || method == "recvbool") {
						if (sock->buffer.size() < 5 || (sock->buffer[0] != 'S' && sock->buffer[0] != 's')) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(false); }
						bool val = (sock->buffer[0] == 'S');
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 5);
						return Destiny::Value(val);
					}
					if (method == "recvstring") {
						if (sock->buffer.size() < 6 || sock->buffer[0] != 'A') { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(""); }
						size_t len = sock->buffer[5];
						if (sock->buffer.size() < 6 + len) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(""); }
						std::string s(reinterpret_cast<const char*>(sock->buffer.data() + 6), len);
						sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + 6 + len);
						return Destiny::Value(std::move(s));
					}
				}

				if (is_client_root || is_client_raw) {
					if (method == "sendrawdata" || method == "send") {
						if (meta.mode != Destiny::SOCKET_RAW) { _host.RecordError(Destiny::ERROR_SOCKETTYPE); return Destiny::Value(false); }
						if (sock->hSocket < 0) { _host.RecordError(Destiny::ERROR_SOCKETNOTOPEN); return Destiny::Value(false); }
						if (args.empty()) return Destiny::Value(false);
						std::string data = args[0].ToString();
						size_t len = args.size() >= 2 && args[1].ToInt() > 0 ? std::min(data.size(), static_cast<size_t>(args[1].ToInt())) : data.size();
						bool ok = SendAllToSocket(*sock, meta, reinterpret_cast<const uint8_t*>(data.data()), len);
						if (!ok) meta.state = Destiny::STATE_ERROR;
						return Destiny::Value(ok);
					}
					if (method == "recvrawdata" || method == "recv") {
						if (meta.mode != Destiny::SOCKET_RAW) { _host.RecordError(Destiny::ERROR_SOCKETTYPE); return Destiny::Value(); }
						_host.PumpClientSocket(idx);
						int type = args.empty() ? Destiny::TYPE_STRING : static_cast<int>(args[0].ToInt());
						int req_len = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : -1;
						size_t avail = sock->buffer.size();
						auto take_bytes = [&](size_t default_n) -> size_t {
							size_t n = (req_len >= 0) ? static_cast<size_t>(req_len) : default_n;
							return std::min(n, avail);
						};
						switch (type) {
							case Destiny::TYPE_VARIABLE:
							case Destiny::TYPE_DWORD: {
								size_t n = take_bytes(4);
								if (avail < 4 && req_len < 0) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
								int32_t v = 0;
								if (n >= 4) v = ReadLE<int32_t>(sock->buffer.data());
								else std::memcpy(&v, sock->buffer.data(), n);
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(static_cast<int64_t>(v));
							}
							case Destiny::TYPE_SWITCH: {
								size_t n = take_bytes(1);
								if (avail < 1) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(false); }
								bool v = sock->buffer[0] != 0;
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(v);
							}
							case Destiny::TYPE_DOUBLE: {
								size_t n = take_bytes(8);
								if (avail < 8 && req_len < 0) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0.0); }
								double v = 0.0;
								if (n >= 8) v = ReadLE<double>(sock->buffer.data());
								else std::memcpy(&v, sock->buffer.data(), n);
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(v);
							}
							case Destiny::TYPE_STRING: {
								size_t n = (req_len >= 0) ? std::min(avail, static_cast<size_t>(req_len)) : avail;
								std::string s(reinterpret_cast<const char*>(sock->buffer.data()), n);
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(std::move(s));
							}
							case Destiny::TYPE_BYTE: {
								size_t n = take_bytes(1);
								if (avail < 1) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
								uint8_t v = sock->buffer[0];
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(static_cast<int64_t>(v));
							}
							case Destiny::TYPE_WORD: {
								size_t n = take_bytes(2);
								if (avail < 2 && req_len < 0) { _host.RecordError(Destiny::ERROR_OOB); return Destiny::Value(0); }
								int16_t v = 0;
								if (n >= 2) v = ReadLE<int16_t>(sock->buffer.data());
								else std::memcpy(&v, sock->buffer.data(), n);
								sock->buffer.erase(sock->buffer.begin(), sock->buffer.begin() + n);
								return Destiny::Value(static_cast<int64_t>(v));
							}
							default:
								_host.RecordError(Destiny::ERROR_VALUE);
								return Destiny::Value();
						}
					}
				}
			}

			// String object
			if (obj == "string") {
				if ((method == "length" || method == "len") && !args.empty()) {
					std::string tmp;
					std::string_view sv = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp = args[0].ToString());
					return Destiny::Value(static_cast<int64_t>(StringLengthCp1252(sv)));
				}
				if (method == "ord" && args.size() >= 2) {
					std::string tmp;
					std::string_view sv = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp = args[0].ToString());
					int64_t idx = args[1].ToInt();
					int byte_val = (idx >= 0) ? Cp1252ByteAt(sv, static_cast<size_t>(idx)) : -1;
					if (byte_val < 0) {
						_host.RecordError(Destiny::ERROR_STRINGRANGE);
						return Destiny::Value(0);
					}
					return Destiny::Value(static_cast<int64_t>(byte_val));
				}
				if (method == "chr" && !args.empty()) {
					int64_t code = args[0].ToInt();
					int64_t count = args.size() >= 2 ? args[1].ToInt() : 1;
					if (code < 0 || code > 255 || count < 0) {
						_host.RecordError(Destiny::ERROR_VALUE);
						return Destiny::Value("");
					}
					if (code < 0x80) {
						return Destiny::Value(std::string(static_cast<size_t>(count), static_cast<char>(code)));
					}
					return Destiny::Value(Cp1252ToUtf8(std::string(static_cast<size_t>(count), static_cast<char>(code))));
				}
				if ((method == "substr" || method == "sub") && args.size() >= 2) {
					std::string tmp;
					std::string_view sv = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp = args[0].ToString());
					std::string str = Utf8ToCp1252(sv);
					int64_t raw_pos = args[1].ToInt();
					if (raw_pos < 0) raw_pos += static_cast<int64_t>(str.size());
					if (str.empty()) return Destiny::Value("");
					if (raw_pos < 0 || static_cast<size_t>(raw_pos) >= str.size()) {
						_host.RecordError(Destiny::ERROR_STRINGRANGE);
						return Destiny::Value("");
					}
					size_t len = std::string::npos;
					if (args.size() >= 3) {
						int64_t raw_len = args[2].ToInt();
						if (raw_len == 0) return Destiny::Value("");
						if (raw_len > 0) len = static_cast<size_t>(raw_len);
					}
					return Destiny::Value(Cp1252ToUtf8(str.substr(static_cast<size_t>(raw_pos), len)));
				}
				if (method == "ltrim" && !args.empty()) {
					std::string str = args[0].ToString();
					std::string chars = args.size() >= 2 ? args[1].ToString() : " ";
					size_t first = str.find_first_not_of(chars);
					return Destiny::Value(first == std::string::npos ? "" : str.substr(first));
				}
				if (method == "rtrim" && !args.empty()) {
					std::string str = args[0].ToString();
					std::string chars = args.size() >= 2 ? args[1].ToString() : " ";
					size_t last = str.find_last_not_of(chars);
					return Destiny::Value(last == std::string::npos ? "" : str.substr(0, last + 1));
				}
				if (method == "trim" && !args.empty()) {
					std::string str = args[0].ToString();
					std::string chars = args.size() >= 2 ? args[1].ToString() : " ";
					size_t first = str.find_first_not_of(chars);
					if (first == std::string::npos) return Destiny::Value("");
					size_t last = str.find_last_not_of(chars);
					return Destiny::Value(str.substr(first, last - first + 1));
				}
				if ((method == "lower" || method == "tolower") && !args.empty()) return Destiny::Value(Utils::LowerCase(args[0].ToString()));
				if ((method == "upper" || method == "toupper") && !args.empty()) return Destiny::Value(Utils::UpperCase(args[0].ToString()));
				if (method == "replace" && args.size() >= 3) {
					std::string src = args[0].ToString();
					std::string find_s = args[1].ToString();
					std::string rep_s = args[2].ToString();
					bool cs = args.size() >= 4 ? args[3].ToBool() : true;
					if (cs || find_s.empty()) return Destiny::Value(Utils::ReplaceAll(src, find_s, rep_s));
					std::string lower_src = Utils::LowerCase(src);
					std::string lower_find = Utils::LowerCase(find_s);
					std::string out;
					size_t pos = 0;
					while (true) {
						size_t found = lower_src.find(lower_find, pos);
						if (found == std::string::npos) { out += src.substr(pos); break; }
						out += src.substr(pos, found - pos) + rep_s;
						pos = found + find_s.size();
					}
					return Destiny::Value(std::move(out));
				}
				if ((method == "pos" || method == "instr") && args.size() >= 2) {
					std::string tmp0, tmp1;
					std::string_view sv0 = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp0 = args[0].ToString());
					std::string_view sv1 = args[1].IsString() ? std::string_view(args[1].GetStrRef()) : std::string_view(tmp1 = args[1].ToString());
					std::string src = Utf8ToCp1252(sv0);
					std::string find_s = Utf8ToCp1252(sv1);
					int64_t start = args.size() >= 3 ? args[2].ToInt() : 0;
					bool cs = args.size() >= 4 ? args[3].ToBool() : true;
					bool rev = args.size() >= 5 ? args[4].ToBool() : false;
					if (start < 0) start += static_cast<int64_t>(src.size());
					if (start < 0 || (!src.empty() && static_cast<size_t>(start) >= src.size())) {
						_host.RecordError(Destiny::ERROR_STRINGRANGE);
						return Destiny::Value(-1);
					}
					if (find_s.empty()) return Destiny::Value(start);
					std::string hay = cs ? src : Utils::LowerCase(src);
					std::string ndl = cs ? find_s : Utils::LowerCase(find_s);
					size_t found = rev ? hay.rfind(ndl) : hay.find(ndl, static_cast<size_t>(start));
					if (found == std::string::npos || (rev && static_cast<int64_t>(found) < start)) return Destiny::Value(-1);
					return Destiny::Value(static_cast<int64_t>(found));
				}
				if (method == "compare" && args.size() >= 2) {
					std::string tmp0, tmp1;
					std::string_view s1 = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp0 = args[0].ToString());
					std::string_view s2 = args[1].IsString() ? std::string_view(args[1].GetStrRef()) : std::string_view(tmp1 = args[1].ToString());
					bool cs = args.size() >= 3 ? args[2].ToBool() : true;
					return Destiny::Value(cs ? (s1 == s2) : (Utils::LowerCase(std::string(s1)) == Utils::LowerCase(std::string(s2))));
				}
				if (method == "comparelex" && args.size() >= 2) {
					std::string s1 = args[0].ToString();
					std::string s2 = args[1].ToString();
					bool cs = args.size() >= 3 ? args[2].ToBool() : true;
					if (!cs) { s1 = Utils::LowerCase(s1); s2 = Utils::LowerCase(s2); }
					int c = s1.compare(s2);
					return Destiny::Value(c < 0 ? -1 : c > 0 ? 1 : 0);
				}
				if (method == "reverse" && !args.empty()) {
					std::string tmp;
					std::string_view sv = args[0].IsString() ? std::string_view(args[0].GetStrRef()) : std::string_view(tmp = args[0].ToString());
					std::string str = Utf8ToCp1252(sv);
					std::reverse(str.begin(), str.end());
					return Destiny::Value(Cp1252ToUtf8(str));
				}
				if (method == "fill" && args.size() >= 2) {
					std::string pattern = args[0].ToString();
					int64_t count = args[1].ToInt();
					std::string between = args.size() >= 3 ? args[2].ToString() : "";
					if (count < 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(""); }
					std::string out;
					for (int64_t i = 0; i < count; ++i) {
						if (i > 0 && !between.empty()) out += between;
						out += pattern;
					}
					return Destiny::Value(std::move(out));
				}
				if (method == "format" && args.size() >= 2) {
					bool dec_comma = args.size() >= 3 ? args[2].ToBool() : _host.EffectiveDecimalComma();
					return Destiny::Value(FormatDestinyNumber(args[0].ToString(), args[1], dec_comma));
				}
				if (method == "weekdayname" && !args.empty()) {
					int weekday = static_cast<int>(args[0].ToInt());
					bool is_short = args.size() >= 2 ? args[1].ToBool() : false;
					int lang = args.size() >= 3 ? static_cast<int>(args[2].ToInt()) : _host.EffectiveLanguage();
					if (weekday >= 0 && weekday <= 6) {
						static constexpr const char* kDeuLong[7]  = { "Sonntag", "Montag", "Dienstag", "Mittwoch", "Donnerstag", "Freitag", "Samstag" };
						static constexpr const char* kDeuShort[7] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
						static constexpr const char* kEngLong[7]  = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
						static constexpr const char* kEngShort[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
						const char* const* tbl = (lang == 0) ? (is_short ? kDeuShort : kDeuLong) : (is_short ? kEngShort : kEngLong);
						return Destiny::Value(std::string(tbl[weekday]));
					}
					_host.RecordError(Destiny::ERROR_VALUE);
					return Destiny::Value("");
				}
				if (method == "monthname" && !args.empty()) {
					int month = static_cast<int>(args[0].ToInt());
					bool is_short = args.size() >= 2 ? args[1].ToBool() : false;
					int lang = args.size() >= 3 ? static_cast<int>(args[2].ToInt()) : _host.EffectiveLanguage();
					if (month >= 1 && month <= 12) {
						static constexpr const char* kDeuLong[12]  = { "Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober", "November", "Dezember" };
						static constexpr const char* kDeuShort[12] = { "Jan", "Feb", "Mrz", "Apr", "Mai", "Jun", "Jul", "Aug", "Sep", "Okt", "Nov", "Dez" };
						static constexpr const char* kEngLong[12]  = { "January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December" };
						static constexpr const char* kEngShort[12] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
						const char* const* tbl = (lang == 0) ? (is_short ? kDeuShort : kDeuLong) : (is_short ? kEngShort : kEngLong);
						return Destiny::Value(std::string(tbl[month - 1]));
					}
					_host.RecordError(Destiny::ERROR_VALUE);
					return Destiny::Value("");
				}
			}

			// Convert object (signed Word + DecimalComma on String(double))
			if (obj == "convert") {
				if (method == "byte" && !args.empty()) {
					int64_t v = args[0].IsFloat() ? std::llround(args[0].ToFloat()) : args[0].ToInt();
					if (v < 0 || v > 255) { _host.RecordError(Destiny::ERROR_RANGE); return Destiny::Value(0); }
					_last_int_bytes = 1;
					return Destiny::Value(v);
				}
				if (method == "word" && !args.empty()) {
					int64_t v = args[0].IsFloat() ? std::llround(args[0].ToFloat()) : args[0].ToInt();
					if (v < -32768 || v > 32767) { _host.RecordError(Destiny::ERROR_RANGE); return Destiny::Value(0); }
					_last_int_bytes = 2;
					return Destiny::Value(v);
				}
				if ((method == "dword" || method == "int") && !args.empty()) {
					int64_t v = args[0].IsFloat() ? std::llround(args[0].ToFloat()) : args[0].ToInt();
					if (v < -2147483648LL || v > 2147483647LL) { _host.RecordError(Destiny::ERROR_RANGE); return Destiny::Value(0); }
					_last_int_bytes = 4;
					return Destiny::Value(v);
				}
				if ((method == "float" || method == "double") && !args.empty()) return Destiny::Value(args[0].ToFloat());
				if (method == "string" && !args.empty()) {
					std::string s = args[0].ToString();
					if (args[0].IsFloat() && _host.EffectiveDecimalComma()) {
						std::replace(s.begin(), s.end(), '.', ',');
					}
					return Destiny::Value(std::move(s));
				}
				if ((method == "switch" || method == "bool") && !args.empty()) return Destiny::Value(args[0].ToBool());
				if (method == "angle" && args.size() >= 3) {
					double val = args[0].ToFloat();
					int from_fmt = static_cast<int>(args[1].ToInt());
					int to_fmt = static_cast<int>(args[2].ToInt());
					auto unit_scale = [](int fmt) -> double {
						switch (fmt) {
							case 1: return 360.0;
							case 2: return 2.0 * kPi;
							case 3: return 400.0;
							case 4: return 256.0;
							default: return 0.0;
						}
					};
					double sf = unit_scale(from_fmt);
					double st = unit_scale(to_fmt);
					if (sf == 0.0 || st == 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); }
					return Destiny::Value(val * (st / sf));
				}
			}

			// Keyboard object
			if (obj == "keyboard") {
				auto is_vk_down = [](int vk) -> bool {
					if (vk == 1) return Input::IsRawKeyPressed(Input::Keys::MOUSE_LEFT);
					if (vk == 2) return Input::IsRawKeyPressed(Input::Keys::MOUSE_RIGHT);
					if (vk == 4) return Input::IsRawKeyPressed(Input::Keys::MOUSE_MIDDLE);
					if (vk == 0x10) return Input::IsRawKeyPressed(Input::Keys::SHIFT) || Input::IsRawKeyPressed(Input::Keys::LSHIFT) || Input::IsRawKeyPressed(Input::Keys::RSHIFT);
					if (vk == 0x11) return Input::IsRawKeyPressed(Input::Keys::CTRL) || Input::IsRawKeyPressed(Input::Keys::LCTRL) || Input::IsRawKeyPressed(Input::Keys::RCTRL);
					if (vk == 0x12) return Input::IsRawKeyPressed(Input::Keys::ALT) || Input::IsRawKeyPressed(Input::Keys::LALT) || Input::IsRawKeyPressed(Input::Keys::RALT);
					auto key = RuntimePatches::VirtualKeys::VirtualKeyToInputKey(vk);
					return key != Input::Keys::NONE && Input::IsRawKeyPressed(key);
				};
				if ((method == "ispressed" || method == "keydown" || method == "getasynckeystate") && !args.empty()) {
					return Destiny::Value(is_vk_down(static_cast<int>(args[0].ToInt())));
				}
				if (method == "getkeystate" && !args.empty()) {
					return Destiny::Value(is_vk_down(static_cast<int>(args[0].ToInt())) ? -32768 : 0);
				}
				if (method == "getkey") {
					int start = args.empty() ? 0 : static_cast<int>(args[0].ToInt());
					if (start >= 254 || start < 0) start = 0;
					for (int vk = start + 1; vk <= 254; ++vk) {
						if (vk == 20 || vk == 144 || vk == 145) {
							continue;
						}
						if (is_vk_down(vk)) return Destiny::Value(vk);
					}
					return Destiny::Value(0);
				}
				if (method == "getkeytext") {
					int trig = _host.PollTriggeredVirtualKey();
					if (trig == 0) {
						return Destiny::Value(0);
					}
					if (trig == 13 || trig == 10) return Destiny::Value(13);
					if (trig == 27) return Destiny::Value(27);
					if (trig == 8) return Destiny::Value(8);
					if (trig == 190 || trig == 110) return Destiny::Value('.');
					if (trig == 188) return Destiny::Value(',');
					if (trig == 189 || trig == 109) return Destiny::Value((trig == 189 && is_vk_down(0x10)) ? '_' : '-');
					if (trig == 187) return Destiny::Value(is_vk_down(0x10) ? '+' : '=');
					if (trig == 107) return Destiny::Value('+');
					if (trig == 106) return Destiny::Value('*');
					if (trig == 111) return Destiny::Value('/');
					if (trig >= 96 && trig <= 105) {
						trig -= 48;
					} else if (trig >= 'A' && trig <= 'Z' && !is_vk_down(0x10)) {
						trig = trig - 'A' + 'a';
					} else if (trig >= '0' && trig <= '9' && is_vk_down(0x10)) {
						static constexpr char kShiftDigits[11] = ")!@#$%^&*(";
						trig = kShiftDigits[trig - '0'];
					}
					return Destiny::Value((trig >= 32 && trig <= 126) ? trig : 0);
				}
				if (method == "setkeystate" && args.size() >= 2) {
					int vk = static_cast<int>(args[0].ToInt());
					int state = static_cast<int>(args[1].ToInt());
					auto key = RuntimePatches::VirtualKeys::VirtualKeyToInputKey(vk);
					if (key != Input::Keys::NONE) {
						if (state == Destiny::KEYSTATE_UP) {
							Input::SimulateKeyUp(key);
						} else {
							Input::SimulateKeyDown(key);
						}
					}
					return Destiny::Value();
				}
			}

			// Game object
			if (obj == "game") {
				if (method == "quit") {
					if (Scene::Find(Scene::GameBrowser)) Scene::PopUntil(Scene::GameBrowser);
					else Player::exit_flag = true;
					return Destiny::Value();
				}
				if (method == "save" && !args.empty()) {
					int slot = static_cast<int>(args[0].ToInt());
					if (slot <= 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					Scene_Save::Save(FileFinder::Save(), slot);
					return Destiny::Value();
				}
				if (method == "load" && !args.empty()) {
					int slot = static_cast<int>(args[0].ToInt());
					if (slot <= 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(); }
					auto savefs = FileFinder::Save();
					std::string filename = Scene_Save::GetSaveFilename(savefs, slot);
					if (savefs.Exists(filename)) Player::LoadSavegame(filename, slot);
					else _host.RecordError(Destiny::ERROR_CANTACCESSSAVESLOT);
					return Destiny::Value();
				}
				if (method == "slotexists" && !args.empty()) {
					int slot = static_cast<int>(args[0].ToInt());
					if (slot <= 0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(false); }
					auto savefs = FileFinder::Save();
					return Destiny::Value(savefs.Exists(Scene_Save::GetSaveFilename(savefs, slot)));
				}
			}

			// Math object (includes Exp = 10^x, Sqrt(x, root), Rand(min, max))
			if (obj == "math") {
				auto to_rad = [](double a, int fmt) {
					switch (fmt) {
						case 1: return a * (kPi / 180.0);
						case 2: return a;
						case 3: return a * (kPi / 200.0);
						case 4: return a * (kPi / 128.0);
						default: return a;
					}
				};
				auto from_rad = [](double r, int fmt) {
					switch (fmt) {
						case 1: return r * (180.0 / kPi);
						case 2: return r;
						case 3: return r * (200.0 / kPi);
						case 4: return r * (128.0 / kPi);
						default: return r;
					}
				};
				int fmt = args.size() > 1 ? static_cast<int>(args[1].ToInt()) : 2;

				if (method == "sin" && !args.empty()) return Destiny::Value(std::sin(to_rad(args[0].ToFloat(), fmt)));
				if (method == "cos" && !args.empty()) return Destiny::Value(std::cos(to_rad(args[0].ToFloat(), fmt)));
				if (method == "tan" && !args.empty()) return Destiny::Value(std::tan(to_rad(args[0].ToFloat(), fmt)));
				if (method == "cot" && !args.empty()) { double t = std::tan(to_rad(args[0].ToFloat(), fmt)); return Destiny::Value(t != 0.0 ? 1.0 / t : 0.0); }
				if (method == "sec" && !args.empty()) { double c = std::cos(to_rad(args[0].ToFloat(), fmt)); return Destiny::Value(c != 0.0 ? 1.0 / c : 0.0); }
				if (method == "csc" && !args.empty()) { double s = std::sin(to_rad(args[0].ToFloat(), fmt)); return Destiny::Value(s != 0.0 ? 1.0 / s : 0.0); }
				if (method == "asin" && !args.empty()) return Destiny::Value(from_rad(std::asin(std::clamp(args[0].ToFloat(), -1.0, 1.0)), fmt));
				if (method == "acos" && !args.empty()) return Destiny::Value(from_rad(std::acos(std::clamp(args[0].ToFloat(), -1.0, 1.0)), fmt));
				if (method == "atan" && !args.empty()) return Destiny::Value(from_rad(std::atan(args[0].ToFloat()), fmt));
				if (method == "acot" && !args.empty()) return Destiny::Value(from_rad(kPi / 2.0 - std::atan(args[0].ToFloat()), fmt));
				if (method == "asec" && !args.empty()) { double x = args[0].ToFloat(); return Destiny::Value(std::fabs(x) >= 1.0 ? from_rad(std::acos(1.0 / x), fmt) : 0.0); }
				if (method == "acsc" && !args.empty()) { double x = args[0].ToFloat(); return Destiny::Value(std::fabs(x) >= 1.0 ? from_rad(std::asin(1.0 / x), fmt) : 0.0); }
				if (method == "sinh" && !args.empty()) return Destiny::Value(std::sinh(args[0].ToFloat()));
				if (method == "cosh" && !args.empty()) return Destiny::Value(std::cosh(args[0].ToFloat()));
				if (method == "tanh" && !args.empty()) return Destiny::Value(std::tanh(args[0].ToFloat()));
				if (method == "coth" && !args.empty()) { double t = std::tanh(args[0].ToFloat()); return Destiny::Value(t != 0.0 ? 1.0 / t : 0.0); }
				if (method == "sech" && !args.empty()) return Destiny::Value(1.0 / std::cosh(args[0].ToFloat()));
				if (method == "csch" && !args.empty()) { double s = std::sinh(args[0].ToFloat()); return Destiny::Value(s != 0.0 ? 1.0 / s : 0.0); }
				if (method == "asinh" && !args.empty()) return Destiny::Value(std::asinh(args[0].ToFloat()));
				if (method == "acosh" && !args.empty()) return Destiny::Value(std::acosh(std::max(1.0, args[0].ToFloat())));
				if (method == "atanh" && !args.empty()) return Destiny::Value(std::atanh(args[0].ToFloat()));
				if (method == "acoth" && !args.empty()) { double x = args[0].ToFloat(); return Destiny::Value(std::fabs(x) > 1.0 ? std::atanh(1.0 / x) : 0.0); }
				if (method == "asech" && !args.empty()) { double x = args[0].ToFloat(); return Destiny::Value(x > 0.0 && x <= 1.0 ? std::acosh(1.0 / x) : 0.0); }
				if (method == "acsch" && !args.empty()) { double x = args[0].ToFloat(); return Destiny::Value(x != 0.0 ? std::asinh(1.0 / x) : 0.0); }
				if (method == "exp" && !args.empty()) return Destiny::Value(std::pow(10.0, args[0].ToFloat()));
				if ((method == "pow" || method == "power") && args.size() >= 2) return Destiny::Value(std::pow(args[0].ToFloat(), args[1].ToFloat()));
				if (method == "sqrt" && !args.empty()) {
					double x = args[0].ToFloat();
					if (args.size() >= 2) {
						double root = args[1].ToFloat();
						if (root == 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); }
						return Destiny::Value(std::pow(x, 1.0 / root));
					}
					if (x < 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); }
					return Destiny::Value(std::sqrt(x));
				}
				if (method == "lg" && !args.empty()) { double x = args[0].ToFloat(); if (x <= 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); } return Destiny::Value(std::log10(x)); }
				if (method == "ln" && !args.empty()) { double x = args[0].ToFloat(); if (x <= 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); } return Destiny::Value(std::log(x)); }
				if (method == "lb" && !args.empty()) { double x = args[0].ToFloat(); if (x <= 0.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); } return Destiny::Value(std::log2(x)); }
				if (method == "log" && args.size() >= 2) {
					double x = args[0].ToFloat();
					double base = args[1].ToFloat();
					if (x <= 0.0 || base <= 0.0 || base == 1.0) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(0.0); }
					return Destiny::Value(std::log(x) / std::log(base));
				}
				if (method == "abs" && !args.empty()) return Destiny::Value(std::fabs(args[0].ToFloat()));
				if ((method == "int" || method == "integer") && !args.empty()) return Destiny::Value(std::trunc(args[0].ToFloat()));
				if ((method == "scale" || method == "dec" || method == "decimal") && !args.empty()) { double v = args[0].ToFloat(); return Destiny::Value(v - std::trunc(v)); }
				if (method == "round" && !args.empty()) { int dec = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0; double f = std::pow(10.0, dec); return Destiny::Value(std::round(args[0].ToFloat() * f) / f); }
				if ((method == "roundup" || method == "ceil") && !args.empty()) { int dec = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0; double f = std::pow(10.0, dec); return Destiny::Value(std::ceil(args[0].ToFloat() * f) / f); }
				if ((method == "rounddown" || method == "floor") && !args.empty()) { int dec = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0; double f = std::pow(10.0, dec); return Destiny::Value(std::floor(args[0].ToFloat() * f) / f); }
				if (method == "cmp" && args.size() >= 2) { double a = args[0].ToFloat(), b = args[1].ToFloat(); return Destiny::Value(a > b ? 1 : (a < b ? -1 : 0)); }
				if (method == "min" && args.size() >= 2) return (args[0].IsFloat() || args[1].IsFloat()) ? Destiny::Value(std::min(args[0].ToFloat(), args[1].ToFloat())) : Destiny::Value(std::min(args[0].ToInt(), args[1].ToInt()));
				if (method == "max" && args.size() >= 2) return (args[0].IsFloat() || args[1].IsFloat()) ? Destiny::Value(std::max(args[0].ToFloat(), args[1].ToFloat())) : Destiny::Value(std::max(args[0].ToInt(), args[1].ToInt()));
				if ((method == "rand" || method == "rnd" || method == "random") && !args.empty()) {
					if (args.size() == 1) {
						int32_t max_val = static_cast<int32_t>(args[0].ToInt());
						return Destiny::Value(max_val > 0 ? static_cast<int64_t>(Rand::GetRandomNumber(0, max_val - 1)) : 0);
					}
					int32_t min_val = static_cast<int32_t>(args[0].ToInt());
					int32_t max_val = static_cast<int32_t>(args[1].ToInt());
					if (max_val < min_val) std::swap(min_val, max_val);
					return Destiny::Value(static_cast<int64_t>(Rand::GetRandomNumber(min_val, max_val)));
				}
			}

			// Actor[], Item[], Skill[], Event[] methods
			if (obj.rfind("actor_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				if (auto* actor = Main_Data::game_actors->GetActor(id)) {
					if (method == "hasskill" && !args.empty()) return Destiny::Value(actor->IsSkillLearned(static_cast<int>(args[0].ToInt())));
					if (method == "hascondition" && !args.empty()) {
						int cid = static_cast<int>(args[0].ToInt());
						return Destiny::Value(cid == 0 ? actor->GetInflictedStates().empty() : actor->HasState(cid));
					}
				}
			}
			if (obj.rfind("item_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 5);
				if (const auto* it = lcf::ReaderUtil::GetElement(lcf::Data::items, id)) {
					if (method == "usablebyactor" && !args.empty()) {
						int aid = static_cast<int>(args[0].ToInt());
						if (auto* actor = Main_Data::game_actors->GetActor(aid)) return Destiny::Value(actor->IsItemUsable(id));
						return Destiny::Value(false);
					}
					if (method == "hasattribute" && !args.empty()) {
						size_t aid = static_cast<size_t>(args[0].ToInt());
						return Destiny::Value(aid >= 1 && aid <= it->attribute_set.size() && it->attribute_set[aid - 1]);
					}
					if (method == "hascondition" && !args.empty()) {
						size_t cid = static_cast<size_t>(args[0].ToInt());
						return Destiny::Value(cid >= 1 && cid <= it->state_set.size() && it->state_set[cid - 1]);
					}
				}
			}
			if (obj.rfind("skill_", 0) == 0 && EndsWith(obj, ".normal")) {
				int id = std::atoi(obj.c_str() + 6);
				if (const auto* sk = lcf::ReaderUtil::GetElement(lcf::Data::skills, id)) {
					if (method == "hascondition" && !args.empty()) {
						size_t cid = static_cast<size_t>(args[0].ToInt());
						return Destiny::Value(cid >= 1 && cid <= sk->state_effects.size() && sk->state_effects[cid - 1]);
					}
					if (method == "hasattribute" && !args.empty()) {
						size_t aid = static_cast<size_t>(args[0].ToInt());
						return Destiny::Value(aid >= 1 && aid <= sk->attribute_effects.size() && sk->attribute_effects[aid - 1]);
					}
				}
			}
			if (obj.rfind("event_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 6);
				if (method == "canmoveto" && !args.empty()) {
					if (Game_Character* ch = ResolveCharacterFromHandle(10000 + id)) {
						int dir = static_cast<int>(args[0].ToInt());
						if (dir < 0 || dir >= 8) { _host.RecordError(Destiny::ERROR_VALUE); return Destiny::Value(false); }
						int dx = Game_Character::GetDxFromDirection(dir);
						int dy = Game_Character::GetDyFromDirection(dir);
						return Destiny::Value(ch->CheckWay(ch->GetX(), ch->GetY(), ch->GetX() + dx, ch->GetY() + dy));
					}
				}
			}

			// Panorama.LoadFromFile()
			if (obj == "panorama" && method == "loadfromfile" && !args.empty()) {
				Game_Map::Parallax::Params params = Game_Map::Parallax::GetParams();
				params.name = args[0].ToString();
				Game_Map::Parallax::ChangeBG(params);
				return Destiny::Value();
			}

			// Picture object erase / loadfromfile
			if (obj.rfind("picture_", 0) == 0 && obj.find('.') == std::string::npos) {
				int id = std::atoi(obj.c_str() + 8);
				if (method == "erase" && id > 0) {
					_host.InvalidateSheet(id);
					_host.ErasePictureAction(id);
					Main_Data::game_pictures->Erase(id);
					return Destiny::Value();
				}
				if (method == "loadfromfile" && id > 0 && !args.empty()) {
					auto& pic = Main_Data::game_pictures->GetPicture(id);
					Game_Pictures::ShowParams params = {};
					params.name = args[0].ToString();
					params.position_x = static_cast<int>(pic.data.current_x);
					params.position_y = static_cast<int>(pic.data.current_y);
					params.fixed_to_map = pic.data.fixed_to_map;
					params.magnify_width = static_cast<int>(pic.data.current_magnify);
					params.magnify_height = params.magnify_width;
					params.top_trans = static_cast<int>(pic.data.current_top_trans);
					params.bottom_trans = params.top_trans;
					params.red = static_cast<int>(pic.data.current_red);
					params.green = static_cast<int>(pic.data.current_green);
					params.blue = static_cast<int>(pic.data.current_blue);
					params.saturation = static_cast<int>(pic.data.current_sat);
					params.use_transparent_color = pic.data.use_transparent_color;
					_host.InvalidateSheet(id);
					Main_Data::game_pictures->Show(id, params);
					return Destiny::Value();
				}
			}

			// AuroraSheet methods (supports X.AuroraSheet.* and Picture[id].*)
			if (IsAuroraTargetObject(obj)) {
				int dst_handle = ResolveAuroraHandle(obj);
				if (dst_handle <= 0) {
					_host.RecordError(Destiny::ERROR_INVALIDHANDLE);
					return Destiny::Value();
				}
				if (method == "create" && args.size() >= 2) {
					int w = static_cast<int>(args[0].ToInt());
					int h = static_cast<int>(args[1].ToInt());
					if (w <= 0 || h <= 0) {
						_host.RecordError(Destiny::ERROR_VALUE);
						return Destiny::Value();
					}
					bool use_transp = args.size() >= 3 ? args[2].ToBool() : true;
					auto& sheet = _host.EmplaceSheet(dst_handle);
					sheet.Create(w, h, true, use_transp, false);
					_host.MarkSheetDirty(dst_handle);
					return Destiny::Value();
				}
				if (method == "free") {
					_host.InvalidateSheet(dst_handle);
					if (dst_handle == Destiny::FACESET_HANDLE) {
						Main_Data::game_system->ClearAuroraFaceBitmap();
					} else if (dst_handle >= 10000) {
						if (Game_Character* ch = ResolveCharacterFromHandle(dst_handle)) {
							ch->ClearAuroraGraphic();
						}
					} else if (dst_handle > 0) {
						_host.ErasePictureAction(dst_handle);
						Main_Data::game_pictures->Erase(dst_handle);
					}
					return Destiny::Value();
				}
				if (method == "loadfromfile" && !args.empty()) {
					std::string norm = FileFinder::MakeCanonical(Utils::ReplaceAll(args[0].ToString(), "\\", "/"), 1);
					auto open_file = [&]() {
						auto is = FileFinder::Save().OpenInputStream(norm);
						if (!is) is = FileFinder::Game().OpenFile(norm);
						return is;
					};
					bool transp = true;
					if (dst_handle > 0 && dst_handle < 10000) {
						if (auto* pic = Main_Data::game_pictures->GetPicturePtr(dst_handle)) {
							transp = pic->data.use_transparent_color;
						}
					}
					auto& sheet = _host.EmplaceSheet(dst_handle);
					bool loaded = false;
					if (auto is = open_file()) {
						loaded = LoadAuroraBinary(is, sheet);
					}
					if (!loaded) {
						if (auto is = open_file()) {
							loaded = LoadIndexedImage(is, transp, sheet);
							if (loaded) sheet.dirty = true;
						}
					}
					if (!loaded) {
						if (auto is = open_file()) {
							if (BitmapRef bmp = Bitmap::Create(std::move(is), transp)) {
								sheet.InitFromBitmap(*bmp, true, transp);
								sheet.dirty = true;
								loaded = true;
							}
						}
					}
					Output::Debug("[Destiny] LoadFromFile('{}') -> handle={}, ok={}, size={}x{}",
						norm, dst_handle, loaded, sheet.width, sheet.height);
					if (!loaded) {
						_host.RecordError(Destiny::ERROR_CANTOPENFILE);
						return Destiny::Value(false);
					}
					_host.MarkSheetDirty(dst_handle);
					return Destiny::Value(true);
				}
				if (method == "saveas" && !args.empty()) {
					auto* sheet = _host.GetSheet(dst_handle);
					if (!sheet) {
						_host.RecordError(Destiny::ERROR_PICTURE);
						return Destiny::Value(false);
					}
					std::string norm = FileFinder::MakeCanonical(Utils::ReplaceAll(args[0].ToString(), "\\", "/"), 1);
					if (!SaveAuroraBinary(norm, *sheet)) {
						_host.RecordError(Destiny::ERROR_CANTACCESSFILE);
						return Destiny::Value(false);
					}
					return Destiny::Value(true);
				}
				if (method == "isempty") {
					auto* sheet = _host.GetSheet(dst_handle);
					return Destiny::Value(!sheet || !sheet->bitmap);
				}

				auto* dst_sheet = _host.GetOrCreateSheet(dst_handle);
				if (!dst_sheet) { _host.RecordError(Destiny::ERROR_PICTURE); return Destiny::Value(); }

				if (method == "flushpalette") {
					dst_sheet->FlushPalette(dst_handle);
					_host.ApplySheetToTarget(dst_handle);
					return Destiny::Value();
				}
				if (method == "fillrect" && args.size() >= 5) {
					dst_sheet->FillRect(
						static_cast<int>(args[0].ToInt()),
						static_cast<int>(args[1].ToInt()),
						static_cast<int>(args[2].ToInt()),
						static_cast<int>(args[3].ToInt()),
						static_cast<uint32_t>(args[4].ToInt()),
						dst_handle
					);
					_host.MarkSheetDirty(dst_handle);
					return Destiny::Value();
				}
				if ((method == "bltrect" || method == "copyrect") && args.size() >= 7) {
					int dx = static_cast<int>(args[0].ToInt());
					int dy = static_cast<int>(args[1].ToInt());
					int src_handle = static_cast<int>(args[2].ToInt());
					int sx1 = static_cast<int>(args[3].ToInt());
					int sy1 = static_cast<int>(args[4].ToInt());
					int sx2 = static_cast<int>(args[5].ToInt());
					int sy2 = static_cast<int>(args[6].ToInt());
					int trans_color = (method == "bltrect" && args.size() >= 8) ? static_cast<int>(args[7].ToInt()) : -1;
					if (src_handle == dst_handle) {
						int w = sx2 - sx1;
						int h = sy2 - sy1;
						bool overlap = !(dx + w <= sx1 || dx >= sx2 || dy + h <= sy1 || dy >= sy2);
						if (overlap) {
							_host.RecordError(Destiny::ERROR_SAMEPICTURE);
							return Destiny::Value();
						}
					}
					if (auto* src_sheet = _host.GetOrCreateSheet(src_handle)) {
						if (src_handle == 89) {
						Output::Debug("[Destiny] SMILEY CopyRect: dst={} ({}x{}) <- src=89 ({}x{}) at ({},{}) from ({},{})-({},{}) | v33={} v36={}",
							dst_handle, dst_sheet->width, dst_sheet->height,
							src_sheet->width, src_sheet->height,
							dx, dy, sx1, sy1, sx2, sy2,
							Main_Data::game_variables->Get(33),
							Main_Data::game_variables->Get(36));
					}
						dst_sheet->BltRect(dx, dy, *src_sheet, sx1, sy1, sx2, sy2, trans_color, dst_handle);
						_host.MarkSheetDirty(dst_handle);
					} else {
						_host.RecordError(Destiny::ERROR_PICTURE);
					}
					return Destiny::Value();
				}
				if (method == "copypalette" && !args.empty()) {
					int src_handle = static_cast<int>(args[0].ToInt());
					if (auto* src_sheet = _host.GetOrCreateSheet(src_handle)) {
						dst_sheet->CopyPalette(*src_sheet, dst_handle);
						_host.MarkSheetDirty(dst_handle);
					}
					return Destiny::Value();
				}
				if (method == "clone" && !args.empty()) {
					int src_handle = static_cast<int>(args[0].ToInt());
					if (auto* src_sheet = _host.GetOrCreateSheet(src_handle)) {
						*dst_sheet = *src_sheet;
						dst_sheet->dirty = true;
						_host.MarkSheetDirty(dst_handle);
					}
					return Destiny::Value();
				}
				if (method == "setpixel" && args.size() >= 3) {
					dst_sheet->SetPixel(static_cast<int>(args[0].ToInt()), static_cast<int>(args[1].ToInt()), static_cast<uint32_t>(args[2].ToInt()), dst_handle);
					_host.MarkSheetDirty(dst_handle);
					return Destiny::Value();
				}
				if (method == "getpixel" && args.size() >= 2) {
					return Destiny::Value(static_cast<int64_t>(dst_sheet->GetPixel(static_cast<int>(args[0].ToInt()), static_cast<int>(args[1].ToInt()))));
				}
				if (method == "drawline" && args.size() >= 5) {
					AuroraDrawLine(*dst_sheet, static_cast<int>(args[0].ToInt()), static_cast<int>(args[1].ToInt()),
						static_cast<int>(args[2].ToInt()), static_cast<int>(args[3].ToInt()), static_cast<uint32_t>(args[4].ToInt()), dst_handle);
					_host.MarkSheetDirty(dst_handle);
					return Destiny::Value();
				}
			}

			// Command object (RPG Maker event commands from DestinyScript)
			if (obj == "command" || obj == "mapevent") {
				if ((method == "getidat" || method == "geteventid") && args.size() >= 2) {
					int x = static_cast<int>(args[args.size() >= 3 ? 1 : 0].ToInt());
					int y = static_cast<int>(args[args.size() >= 3 ? 2 : 1].ToInt());
					int var_out = (args.size() >= 3) ? static_cast<int>(args[0].ToInt()) : 0;
					auto* ev = Game_Map::GetEventAt(x, y, false);
					int ev_id = ev ? ev->GetId() : 0;
					if (var_out > 0) {
						Main_Data::game_variables->Set(var_out, ev_id);
						Game_Map::SetNeedRefreshForVarChange(var_out);
					}
					return Destiny::Value(ev_id);
				}
				if (obj == "command") {
					if (method == "getterrainid" && args.size() >= 3) {
						int var_out = static_cast<int>(args[0].ToInt());
						int tid = Game_Map::GetTerrainTag(static_cast<int>(args[1].ToInt()), static_cast<int>(args[2].ToInt()));
						if (var_out > 0) { Main_Data::game_variables->Set(var_out, tid); Game_Map::SetNeedRefreshForVarChange(var_out); }
						return Destiny::Value(tid);
					}
					if (method == "changeswitch" && args.size() >= 2) {
						int sid = static_cast<int>(args[0].ToInt());
						int op = static_cast<int>(args[1].ToInt());
						if (sid > 0) {
							bool val = (op == 0) ? true : (op == 1) ? false : !Main_Data::game_switches->Get(sid);
							Main_Data::game_switches->Set(sid, val);
							Game_Map::SetNeedRefreshForSwitchChange(sid);
						}
						return Destiny::Value();
					}
					if (method == "changeswitchrange" && args.size() >= 3) {
						int s1 = static_cast<int>(args[0].ToInt());
						int s2 = static_cast<int>(args[1].ToInt());
						int op = static_cast<int>(args[2].ToInt());
						for (int sid = s1; sid <= s2; ++sid) {
							if (sid > 0) {
								bool val = (op == 0) ? true : (op == 1) ? false : !Main_Data::game_switches->Get(sid);
								Main_Data::game_switches->Set(sid, val);
								Game_Map::SetNeedRefreshForSwitchChange(sid);
							}
						}
						return Destiny::Value();
					}
					if (method == "addgold" && !args.empty()) { Main_Data::game_party->GainGold(static_cast<int>(args[0].ToInt())); return Destiny::Value(); }
					if (method == "subtractgold" && !args.empty()) { Main_Data::game_party->LoseGold(static_cast<int>(args[0].ToInt())); return Destiny::Value(); }
					if (method == "additem" && !args.empty()) {
						Main_Data::game_party->AddItem(static_cast<int>(args[0].ToInt()), args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 1);
						Game_Map::SetNeedRefresh(true);
						return Destiny::Value();
					}
					if (method == "removeitem" && !args.empty()) {
						Main_Data::game_party->RemoveItem(static_cast<int>(args[0].ToInt()), args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 1);
						Game_Map::SetNeedRefresh(true);
						return Destiny::Value();
					}
					if (method == "addactor" && !args.empty()) {
						Main_Data::game_party->AddActor(static_cast<int>(args[0].ToInt()));
						Game_Map::SetNeedRefresh(true);
						return Destiny::Value();
					}
					if (method == "removeactor" && !args.empty()) {
						Main_Data::game_party->RemoveActor(static_cast<int>(args[0].ToInt()));
						Game_Map::SetNeedRefresh(true);
						return Destiny::Value();
					}
					if (method == "fullrecovery" && !args.empty()) {
						int aid = static_cast<int>(args[0].ToInt());
						if (aid == 0) {
							for (auto* a : Main_Data::game_party->GetActors()) a->FullHeal();
						} else if (auto* a = Main_Data::game_actors->GetActor(aid)) {
							a->FullHeal();
						}
						return Destiny::Value();
					}
					if (method == "setscreentone" && args.size() >= 5) {
						Main_Data::game_screen->TintScreen(
							static_cast<int>(args[0].ToInt()),
							static_cast<int>(args[1].ToInt()),
							static_cast<int>(args[2].ToInt()),
							static_cast<int>(args[3].ToInt()),
							static_cast<int>(args[4].ToInt())
						);
						return Destiny::Value();
					}
					if (method == "flashscreen" && args.size() >= 5) {
						Main_Data::game_screen->FlashOnce(
							static_cast<int>(args[0].ToInt()),
							static_cast<int>(args[1].ToInt()),
							static_cast<int>(args[2].ToInt()),
							static_cast<int>(args[3].ToInt()),
							static_cast<int>(args[4].ToInt()) * 6
						);
						return Destiny::Value();
					}
					if (method == "shakescreen" && args.size() >= 3) {
						Main_Data::game_screen->ShakeOnce(
							static_cast<int>(args[0].ToInt()),
							static_cast<int>(args[1].ToInt()),
							static_cast<int>(args[2].ToInt())
						);
						return Destiny::Value();
					}
					if (method == "setweather" || method == "callweathereffect") {
						if (args.size() >= 2) {
							Main_Data::game_screen->SetWeatherEffect(static_cast<int>(args[0].ToInt()), static_cast<int>(args[1].ToInt()));
						}
						return Destiny::Value();
					}
					if (method == "showpicture" && args.size() >= 4) {
						int id = static_cast<int>(args[0].ToInt());
						if (id > 0) {
							Game_Pictures::ShowParams params = {};
							params.name = args[1].ToString();
							params.position_x = static_cast<int>(args[2].ToInt());
							params.position_y = static_cast<int>(args[3].ToInt());
							params.fixed_to_map = args.size() >= 5 ? args[4].ToBool() : false;
							params.magnify_width = args.size() >= 6 ? static_cast<int>(args[5].ToInt()) : 100;
							params.magnify_height = params.magnify_width;
							params.top_trans = args.size() >= 7 ? static_cast<int>(args[6].ToInt()) : 0;
							params.bottom_trans = params.top_trans;
							params.use_transparent_color = args.size() >= 8 ? args[7].ToBool() : true;
							params.red = args.size() >= 9 ? static_cast<int>(args[8].ToInt()) : 100;
							params.green = args.size() >= 10 ? static_cast<int>(args[9].ToInt()) : 100;
							params.blue = args.size() >= 11 ? static_cast<int>(args[10].ToInt()) : 100;
							params.saturation = args.size() >= 12 ? static_cast<int>(args[11].ToInt()) : 100;
							params.effect_mode = args.size() >= 13 ? static_cast<int>(args[12].ToInt()) : 0;
							params.effect_power = args.size() >= 14 ? static_cast<int>(args[13].ToInt()) : 0;
							_host.InvalidateSheet(id);
							Main_Data::game_pictures->Show(id, params);
						}
						return Destiny::Value();
					}
					if (method == "movepicture" && args.size() >= 3) {
						int id = static_cast<int>(args[0].ToInt());
						if (id > 0) {
							Game_Pictures::MoveParams params = {};
							params.position_x = static_cast<int>(args[1].ToInt());
							params.position_y = static_cast<int>(args[2].ToInt());
							params.magnify_width = args.size() >= 4 ? static_cast<int>(args[3].ToInt()) : 100;
							params.magnify_height = params.magnify_width;
							params.top_trans = args.size() >= 5 ? static_cast<int>(args[4].ToInt()) : 0;
							params.bottom_trans = params.top_trans;
							params.red = args.size() >= 6 ? static_cast<int>(args[5].ToInt()) : 100;
							params.green = args.size() >= 7 ? static_cast<int>(args[6].ToInt()) : 100;
							params.blue = args.size() >= 8 ? static_cast<int>(args[7].ToInt()) : 100;
							params.saturation = args.size() >= 9 ? static_cast<int>(args[8].ToInt()) : 100;
							params.effect_mode = args.size() >= 10 ? static_cast<int>(args[9].ToInt()) : 0;
							params.effect_power = args.size() >= 11 ? static_cast<int>(args[10].ToInt()) : 0;
							params.duration = args.size() >= 12 ? static_cast<int>(args[11].ToInt()) : 0;
							Main_Data::game_pictures->Move(id, params);
						}
						return Destiny::Value();
					}
					if (method == "erasepicture" && !args.empty()) {
						int id = static_cast<int>(args[0].ToInt());
						if (id > 0) {
							_host.InvalidateSheet(id);
							_host.ErasePictureAction(id);
							Main_Data::game_pictures->Erase(id);
						}
						return Destiny::Value();
					}
					if (method == "moveevent" && args.size() >= 2) {
						int eid = ResolveSpecialEventId(static_cast<int>(args[0].ToInt()), false);
						if (Game_Character* ch = ResolveCharacterFromHandle(10000 + eid)) {
							lcf::rpg::MoveRoute route;
							route.repeat = false;
							route.skippable = true;
							for (size_t i = 1; i < args.size(); ++i) {
								lcf::rpg::MoveCommand mc;
								mc.command_id = static_cast<int32_t>(args[i].ToInt());
								if ((mc.command_id == 32 || mc.command_id == 33) && i + 1 < args.size()) {
									mc.parameter_a = static_cast<int32_t>(args[++i].ToInt());
								} else if (mc.command_id == 34 && i + 2 < args.size()) {
									mc.parameter_string = lcf::DBString(args[++i].ToString());
									mc.parameter_a = static_cast<int32_t>(args[++i].ToInt());
								} else if (mc.command_id == 35 && i + 4 < args.size()) {
									mc.parameter_string = lcf::DBString(args[++i].ToString());
									mc.parameter_a = static_cast<int32_t>(args[++i].ToInt());
									mc.parameter_b = static_cast<int32_t>(args[++i].ToInt());
									mc.parameter_c = static_cast<int32_t>(args[++i].ToInt());
								}
								route.move_commands.push_back(std::move(mc));
							}
							ch->ForceMoveRoute(route, ch->GetMoveFrequency());
						}
						return Destiny::Value();
					}
					if (method == "showface" && !args.empty()) {
						Main_Data::game_system->SetMessageFaceName(args[0].ToString());
						Main_Data::game_system->SetMessageFaceIndex(args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0);
						Main_Data::game_system->SetMessageFaceRightPosition(args.size() >= 3 ? args[2].ToBool() : Main_Data::game_system->IsMessageFaceRightPosition());
						Main_Data::game_system->SetMessageFaceFlipped(args.size() >= 4 ? args[3].ToBool() : Main_Data::game_system->IsMessageFaceFlipped());
						Main_Data::game_system->ClearAuroraFaceBitmap();
						_host.InvalidateSheet(Destiny::FACESET_HANDLE);
						return Destiny::Value();
					}
					if (method == "teleport" && args.size() >= 3) {
						Main_Data::game_player->ReserveTeleport(static_cast<int>(args[0].ToInt()),
							static_cast<int>(args[1].ToInt()), static_cast<int>(args[2].ToInt()), -1, TeleportTarget::eSkillTeleport);
						return Destiny::Value();
					}
					if (method == "seteventplace" && args.size() >= 3) {
						int eid = ResolveSpecialEventId(static_cast<int>(args[0].ToInt()), false);
						if (Game_Character* ch = ResolveCharacterFromHandle(10000 + eid)) {
							ch->MoveTo(Game_Map::GetMapId(), static_cast<int>(args[1].ToInt()), static_cast<int>(args[2].ToInt()));
						}
						return Destiny::Value();
					}
					if (method == "setherotransparency" && !args.empty()) {
						Main_Data::game_player->SetSpriteHidden(args[0].ToInt() == 0);
						return Destiny::Value();
					}
					if (method == "playmusic" && !args.empty()) {
						lcf::rpg::Music bgm;
						bgm.name = lcf::DBString(args[0].ToString());
						bgm.fadein = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 0;
						bgm.volume = args.size() >= 3 ? static_cast<int>(args[2].ToInt()) : 100;
						bgm.tempo = args.size() >= 4 ? static_cast<int>(args[3].ToInt()) : 100;
						bgm.balance = args.size() >= 5 ? static_cast<int>(args[4].ToInt()) : 50;
						Main_Data::game_system->BgmPlay(bgm);
						return Destiny::Value();
					}
					if (method == "stopmusic") { Main_Data::game_system->BgmStop(); return Destiny::Value(); }
					if (method == "fadeoutmusic" && !args.empty()) { Main_Data::game_system->BgmFade(static_cast<int>(args[0].ToInt())); return Destiny::Value(); }
					if (method == "memorizemusic") { Main_Data::game_system->MemorizeBGM(); return Destiny::Value(); }
					if (method == "playmemorizedmusic") { Main_Data::game_system->PlayMemorizedBGM(); return Destiny::Value(); }
					if (method == "playsound" && !args.empty()) {
						if (_script_key == -21) {
							Output::Debug("[Destiny] PlaySound('{}') in CE -21", args[0].ToString());
						}
						lcf::rpg::Sound se;
						se.name = lcf::DBString(args[0].ToString());
						se.volume = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 100;
						se.tempo = args.size() >= 3 ? static_cast<int>(args[2].ToInt()) : 100;
						se.balance = args.size() >= 4 ? static_cast<int>(args[3].ToInt()) : 50;
						Main_Data::game_system->SePlay(se);
						return Destiny::Value();
					}
					if (method == "setchipset" && !args.empty()) {
						Game_Map::SetChipset(static_cast<int>(args[0].ToInt()));
						if (auto* scene = static_cast<Scene_Map*>(Scene::Find(Scene::Map).get()); scene && scene->spriteset) {
							scene->spriteset->ChipsetUpdated();
						}
						return Destiny::Value();
					}
					if (method == "setenemyencounter" && !args.empty()) { Game_Map::SetEncounterSteps(static_cast<int>(args[0].ToInt())); return Destiny::Value(); }
					if (method == "enableteleport" && !args.empty()) { Main_Data::game_system->SetAllowTeleport(args[0].ToInt() != 0); return Destiny::Value(); }
					if (method == "enableescape" && !args.empty()) { Main_Data::game_system->SetAllowEscape(args[0].ToInt() != 0); return Destiny::Value(); }
					if (method == "enablesavemenu" && !args.empty()) { Main_Data::game_system->SetAllowSave(args[0].ToInt() != 0); return Destiny::Value(); }
					if (method == "enablemenu" && !args.empty()) { Main_Data::game_system->SetAllowMenu(args[0].ToInt() != 0); return Destiny::Value(); }
					if (method == "callcommonevent" && !args.empty()) {
						int ce_id = static_cast<int>(args[0].ToInt());
						if (auto* ce = lcf::ReaderUtil::GetElement(Game_Map::GetCommonEvents(), ce_id)) {
							Game_Interpreter::GetForegroundInterpreter().Push<InterpreterExecutionType::Call>(ce);
						}
						return Destiny::Value();
					}
					if (method == "callevent" && !args.empty()) {
						int event_id = ResolveSpecialEventId(static_cast<int>(args[0].ToInt()), false);
						int page_id = args.size() >= 2 ? static_cast<int>(args[1].ToInt()) : 1;
						if (auto* ev = Game_Map::GetEvent(event_id)) {
							auto& interp = Game_Interpreter::GetForegroundInterpreter();
							if (const auto* page = ev->GetPage(page_id)) {
								interp.Push<InterpreterExecutionType::Call, InterpreterEventType::MapEvent>(page->event_commands, ev->GetId(), page->ID);
							} else {
								interp.Push<InterpreterExecutionType::Call>(ev);
							}
						}
						return Destiny::Value();
					}
					if (method == "fixscreen") { Main_Data::game_player->LockPan(); return Destiny::Value(); }
					if (method == "releasescreen") { Main_Data::game_player->UnlockPan(); return Destiny::Value(); }
					if (method == "cleartimer") { Main_Data::game_party->StopTimer(Main_Data::game_party->Timer1); return Destiny::Value(); }
					if (method == "settimer" && args.size() >= 2) { Main_Data::game_party->SetTimer(Main_Data::game_party->Timer1, static_cast<int>(args[0].ToInt()) * 60 + static_cast<int>(args[1].ToInt())); return Destiny::Value(); }
					if (method == "starttimer" && args.size() >= 2) { Main_Data::game_party->StartTimer(Main_Data::game_party->Timer1, args[0].ToBool(), args[1].ToBool()); return Destiny::Value(); }
					if (method == "stoptimer") { Main_Data::game_party->StopTimer(Main_Data::game_party->Timer1); return Destiny::Value(); }
					if (method == "titlescreen") { Scene::PopUntil(Scene::Title); return Destiny::Value(); }
					if (method == "setsystemgraphic" && !args.empty()) {
						auto stretch = (args.size() >= 2 && args[1].ToInt() != 0)
							? lcf::rpg::System::Stretch_tiled
							: lcf::rpg::System::Stretch_stretch;
						auto font = (args.size() >= 3 && args[2].ToInt() != 0)
							? lcf::rpg::System::Font_mincho
							: lcf::rpg::System::Font_gothic;
						Main_Data::game_system->SetSystemGraphic(args[0].ToString(), stretch, font);
						return Destiny::Value();
					}
					if (method == "wait") {
						int tenths = args.empty() ? 0 : static_cast<int>(args[0].ToInt());
						_pending_wait_frames = (tenths <= 0) ? 1 : (tenths * DEFAULT_FPS / 10);
						_flow = ExecFlow::Pause;
						return Destiny::Value();
					}
				}
			}

			return Destiny::Value();
		}
	}; // class InterpreterContext
} // namespace

// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=
//				Game_Destiny::Main & MainFunctions::Interpreter
// =-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=

bool Game_Destiny::Main(SaveEventExecFrame& frame) {
	int script_key = (frame.event_id > 0) ? frame.event_id : -frame.maniac_event_id;
	if (auto* paused = GetPausedScript(script_key)) {
		if (paused->wait_frames > 0) {
			--paused->wait_frames;
			return false;
		}
	}

	int32_t saved_cmd = frame.current_command;
	std::string script;
	std::string_view script_sv;

	// Zero-copy fast path for single-line ASCII parallel scripts (no Comment_2 lines)
	if (saved_cmd + 1 >= static_cast<int32_t>(frame.commands.size()) ||
		frame.commands[saved_cmd + 1].code != static_cast<int32_t>(EventCommand::Code::Comment_2)) {
		const auto& raw = frame.commands[saved_cmd].string;
		bool all_ascii = true;
		for (unsigned char c : raw) {
			if (c >= 0x80) {
				all_ascii = false;
				break;
			}
		}
		if (all_ascii) {
			std::string_view line(raw.data(), raw.size());
			if (!line.empty() && line[0] == '$') {
				line.remove_prefix(1);
			}
			script_sv = line;
		} else {
			script = ToString(raw);
			if (!script.empty() && script[0] == '$') {
				script_sv = std::string_view(script).substr(1);
			} else {
				script_sv = script;
			}
		}
		++frame.current_command;
	} else {
		script = _interpreter.MakeString(frame);
		script_sv = script;
	}

	if (script_sv.empty()) {
		return true;
	}

	if (script_key == -21 || script_key == -24) {
		Output::Debug("[Destiny] CE {} cmd={}: {}", script_key, saved_cmd, script_sv);
	}

	auto t0 = std::chrono::steady_clock::now();
	bool finished = _interpreter.Execute(script_sv, *this, frame.event_id, script_key);
	auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - t0).count();
	if (ms > 50) {
		Output::Debug("[Destiny] Slow script (key={}): {} ms", script_key, ms);
	}

	if (!finished) {
		// Pause; yielded — HandleDestinyScript restores current_command by frame_idx
		// so Command.CallCommonEvent() reallocations cannot leave a dangling reference.
		return false;
	}
	return true;
}

namespace Destiny {
	namespace MainFunctions {
		std::string Interpreter::MakeString(SaveEventExecFrame& frame) {
			int32_t& current = frame.current_command;
			const std::vector<EventCommand>& cmd_list = frame.commands;
			auto it = cmd_list.begin() + current++;

			std::string first_line = ToString(it->string);
			std::string code;
			if (!first_line.empty() && first_line[0] == '$') {
				code = first_line.substr(1);
			} else {
				code = first_line;
			}
			++it;

			while (it != cmd_list.cend() && it->code == static_cast<int32_t>(EventCommand::Code::Comment_2)) {
				code += "\r\n";
				code += ToString(it->string);
				++current;
				++it;
			}

			return code;
		}

		bool Interpreter::Execute(std::string_view script, Game_Destiny& host, int calling_event_id, int script_key) {
			host.ClearLastError();
			auto& cache = GetTokenCache();
			if (cache.size() > 1024) {
				cache.clear();
			}
			std::string key(script);
			auto it = cache.find(key);
			if (it == cache.end()) {
				Lexer lexer(script);
				std::vector<Token> tokens = lexer.Tokenize();
				if (lexer.HasError()) {
					host.RecordError(lexer.GetErrorCode());
					if (host.IsHalted()) {
						return true;
					}
				}
				it = cache.emplace(std::move(key), std::move(tokens)).first;
			}
			InterpreterContext context(it->second, host, _variables, calling_event_id, script_key);
			return context.Run();
		}

		Value Interpreter::Evaluate(std::string_view expr, Game_Destiny& host, int calling_event_id) {
			auto& cache = GetTokenCache();
			if (cache.size() > 1024) {
				cache.clear();
			}
			std::string key(expr);
			auto it = cache.find(key);
			if (it == cache.end()) {
				Lexer lexer(expr);
				std::vector<Token> tokens = lexer.Tokenize();
				if (lexer.HasError()) {
					host.RecordError(lexer.GetErrorCode());
					if (host.IsHalted()) {
						return Value();
					}
				}
				it = cache.emplace(std::move(key), std::move(tokens)).first;
			}
			InterpreterContext context(it->second, host, _variables, calling_event_id);
			return context.RunExpression();
		}
	} // namespace MainFunctions

	std::string ResolveDestinyTokens(std::string_view text, int calling_event_id) {
		(void)calling_event_id;
		if (!Main_Data::game_destiny) {
			return std::string(text);
		}
		return PendingMessage::ApplyTextInsertingCommands(
			std::string(text), Player::escape_char, Game_Message::CommandCodeInserter);
	}
} // namespace Destiny
