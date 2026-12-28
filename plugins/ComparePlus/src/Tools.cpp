/*
 * This file is part of ComparePlus plugin for Notepad++
 * Copyright (C) 2016-2026 Pavel Nedev (pg.nedev@gmail.com)
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "Tools.h"
#include "ProgressDlg.h"

#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QFileDialog>
#include <QLocale>


// Initialize array of round constants:
// (first 32 bits of the fractional parts of the cube roots of the first 64 primes 2..311)
const uint32_t SHA256::k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};


// Qt port: with a timer of Qt
bool DelayedWork::post(UINT delay_ms)
{
	if (!_timer)
	{
		_timer = new QTimer(qApp);
		_timer->setSingleShot(true);
		QObject::connect(_timer, &QTimer::timeout, _timer, [this]() { onTimer(); });
	}

	_timerId = 1;
	_timer->start(static_cast<int>(delay_ms));

	return true;
}


void DelayedWork::cancel()
{
	_timerId = 0;

	if (_timer)
		_timer->stop();
}


void DelayedWork::onTimer()
{
	// Qt port: a comparison lets the events through while its progress is shown, and nothing may interfere with it
	if (ProgressDlg::Get())
	{
		_timer->start(100);
		return;
	}

	_timerId = 0;
	(*this)();
}


IFStreamLineGetter::IFStreamLineGetter(std::ifstream& ifs) : _ifs(ifs)
{
	if (ifs.good())
	{
		_readBuf.resize(cBuffSize);

		ifs.read(_readBuf.data(), _readBuf.size());

		_countRead = static_cast<size_t>(ifs.gcount());
	}
}


std::string IFStreamLineGetter::get()
{
	std::string lineStr;

	while (true)
	{
		const size_t pos = _readPos;

		if (lineStr.empty() || (lineStr.back() != '\r' && lineStr.back() != '\n'))
		{
			while (_readPos < _countRead &&
					*(_readBuf.data() + _readPos) != '\r' && *(_readBuf.data() + _readPos) != '\n')
				++_readPos;
		}

		while (_readPos < _countRead &&
				(*(_readBuf.data() + _readPos) == '\r' || *(_readBuf.data() + _readPos) == '\n'))
			++_readPos;

		lineStr.append(_readBuf.data() + pos, _readBuf.data() + _readPos);

		if (_readPos < _countRead || !_ifs.good())
			break;

		_ifs.read(_readBuf.data(), _readBuf.size());

		_countRead = static_cast<size_t>(_ifs.gcount());
		_readPos = 0;
	}

	return lineStr;
}


void SHA256::process_chunk(const uint8_t* p, uint32_t* h)
{
	uint32_t ah[8];

	// create a 64-entry message schedule array w[0..63] of 32-bit words
	// (The initial values in w[0..63] don't matter, so many implementations zero them here)
	// copy chunk into first 16 words w[0..15] of the message schedule array
	uint32_t w[64] = {0};

	for (int i = 0; i < 16; ++i)
	{
		w[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
		p += 4;
	}

	// Extend the first 16 words into the remaining 48 words w[16..63] of the message schedule array
	for (int i = 16; i < 64; ++i)
	{
		const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
		const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}

	// Initialize working variables to current hash value
	for (int i = 0; i < 8; ++i)
		ah[i] = h[i];

	// Compression function main loop
	for (int i = 0; i < 64; ++i)
	{
		const uint32_t s1 = rotr(ah[4], 6) ^ rotr(ah[4], 11) ^ rotr(ah[4], 25);
		const uint32_t ch = (ah[4] & ah[5]) ^ (~ah[4] & ah[6]);
		const uint32_t temp1 = ah[7] + s1 + ch + k[i] + w[i];
		const uint32_t s0 = rotr(ah[0], 2) ^ rotr(ah[0], 13) ^ rotr(ah[0], 22);
		const uint32_t maj = (ah[0] & ah[1]) ^ (ah[0] & ah[2]) ^ (ah[1] & ah[2]);
		const uint32_t temp2 = s0 + maj;

		ah[7] = ah[6];
		ah[6] = ah[5];
		ah[5] = ah[4];
		ah[4] = ah[3] + temp1;
		ah[3] = ah[2];
		ah[2] = ah[1];
		ah[1] = ah[0];
		ah[0] = temp1 + temp2;
	}

	// Add the compressed chunk to the current hash value
	for (int i = 0; i < 8; i++)
		h[i] += ah[i];
}


std::vector<uint8_t> SHA256::operator()(const std::vector<char>& vec)
{
	// Note 1: All integers (expect indexes) are 32-bit unsigned integers and addition is calculated modulo 2^32.
	// Note 2: For each round, there is one round constant k[i] and one entry in the message schedule array w[i],
	//			0 = i = 63
	// Note 3: The compression function uses 8 working variables, a through h
	// Note 4: Big-endian convention is used when expressing the constants in this pseudocode,
	//			and when parsing message block data from bytes to words, for example,
	//			the first word of the input message "abc" after padding is 0x61626380

	// Initialize hash values:
	// (first 32 bits of the fractional parts of the square roots of the first 8 primes 2..19)
	uint32_t h[] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

	uint8_t last_chunks[CHUNK_SIZE * 2] = {0};

	const uint8_t* data_p = reinterpret_cast<const uint8_t*>(vec.data());
	size_t remaining_len = vec.size();

	for (size_t remaining_chunks = remaining_len; remaining_chunks;
		--remaining_chunks, remaining_len -= CHUNK_SIZE, data_p += CHUNK_SIZE)
	{
		// Handle last data chunks (one or two depending on data size)
		if (remaining_len < CHUNK_SIZE)
		{
			uint8_t *last_chunks_p = last_chunks;

			if (remaining_len)
			{
				memcpy(last_chunks_p, data_p, remaining_len);
				last_chunks_p += remaining_len;
			}

			data_p = last_chunks;

			*last_chunks_p++ = 0x80;

			size_t space_in_chunk = CHUNK_SIZE - remaining_len - 1;

			// Now:
			// - either there is enough space left for the total length, and we can conclude,
			// - or there is too little space left, and we have to pad the rest of this chunk with zeroes.
			// In the latter case, we will conclude at the next invokation of this function.
			if (space_in_chunk < TOTAL_LEN_LEN)
			{
				remaining_chunks = 2;
				remaining_len = CHUNK_SIZE * 2;

				last_chunks_p = last_chunks + CHUNK_SIZE;
				space_in_chunk = CHUNK_SIZE;
			}
			else
			{
				remaining_chunks = 1;
				remaining_len = CHUNK_SIZE;
			}

			const size_t left = space_in_chunk - TOTAL_LEN_LEN;
			size_t len = vec.size();

			last_chunks_p += left;

			// Storing of len * 8 as a big endian 64-bit without overflow
			last_chunks_p[7] = (uint8_t)(len << 3);
			len >>= 5;

			for (int i = 6; i >= 0; --i)
			{
				last_chunks_p[i] = (uint8_t)len;
				len >>= 8;
			}
		}

		process_chunk(data_p, h);
	}

	std::vector<uint8_t> hash;

	// Produce the final hash value (big-endian)
	for (int i = 0; i < 8; ++i)
	{
		hash.emplace_back((uint8_t)(h[i] >> 24));
		hash.emplace_back((uint8_t)(h[i] >> 16));
		hash.emplace_back((uint8_t)(h[i] >> 8));
		hash.emplace_back((uint8_t)h[i]);
	}

	return hash;
}


// Qt port: these and the ones below are written anew
std::vector<wchar_t> getFromClipboard(bool addLeadingNewLine)
{
	const std::wstring text = QApplication::clipboard()->text().toStdWString();

	if (text.empty())
		return {};

	std::vector<wchar_t> content;
	content.reserve(text.size() + 2);

	if (addLeadingNewLine)
		content.push_back(L'\n'); // Needed for selections alignment after comparing

	content.insert(content.end(), text.begin(), text.end());
	content.push_back(L'\0');

	return content;
}


bool setToClipboard(const std::vector<wchar_t>& txt)
{
	if (!txt.empty())
		QApplication::clipboard()->setText(QString::fromWCharArray(txt.data()));

	return true;
}


void toLowerCase(std::vector<char>& text, int codepage)
{
	const int len = static_cast<int>(text.size());

	std::vector<wchar_t> wText(len);

	wText.resize(bytesToChars(codepage, text.data(), len, wText.data()));

	// The text keeps its length, which its positions count on. The few letters whose other case has another length
	// stay as they are.
	for (wchar_t& ch : wText)
	{
		const wchar_t lower = lowerCase(ch);

		if (lower != ch && charsToBytes(codepage, &lower, 1) == charsToBytes(codepage, &ch, 1))
			ch = lower;
	}

	charsToBytes(codepage, wText.data(), static_cast<int>(wText.size()), text.data());
}


std::wstring commafyInt(intptr_t n)
{
	return QLocale::system().toString(static_cast<qlonglong>(n)).toStdWString();
}


std::wstring MBtoWC(const char* mb, int len, int codepage)
{
	if (!mb || !len)
		return {};

	if (len < 0)
		len = static_cast<int>(strlen(mb));

	std::wstring str(len, L'\0');
	str.resize(bytesToChars(codepage, mb, len, str.data()));

	return str;
}


std::string WCtoMB(const wchar_t* wc, int len, int codepage)
{
	if (!wc || !len)
		return {};

	if (len < 0)
		len = static_cast<int>(wcslen(wc));

	std::string str(charsToBytes(codepage, wc, len), '\0');
	charsToBytes(codepage, wc, len, str.data());

	return str;
}


std::wstring OpenFileDialogCID(HWND hWnd, const wchar_t* title, const std::wstring& filters)
{
	return QDir::toNativeSeparators(QFileDialog::getOpenFileName(hWnd, QString::fromWCharArray(title), QString(),
			QString::fromStdWString(filters))).toStdWString();
}


std::wstring SaveFileDialogCID(HWND hWnd, const wchar_t* title, const std::wstring& filters, const wchar_t* defaultExt)
{
	QFileDialog dialog(hWnd, QString::fromWCharArray(title), QString(), QString::fromStdWString(filters));
	dialog.setAcceptMode(QFileDialog::AcceptSave);
	dialog.setDefaultSuffix(QString::fromWCharArray(defaultExt));

	if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
		return {};

	return QDir::toNativeSeparators(dialog.selectedFiles().constFirst()).toStdWString();
}
