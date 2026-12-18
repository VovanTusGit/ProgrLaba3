#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

#pragma pack(push, 1)
struct WavHeader {
    char chunkId[4];
    uint32_t chunkSize;
    char format[4];
    char subchunk1Id[4];
    uint32_t subchunk1Size;
    uint16_t audioFormat;
    uint16_t numChannels;
    uint32_t sampleRate;
    uint32_t byteRate;
    uint16_t blockAlign;
    uint16_t bitsPerSample;
    char subchunk2Id[4];
    uint32_t subchunk2Size;
};
#pragma pack(pop)

inline int16_t clamp(int v) {
    if (v < -32768) return -32768;
    if (v > 32767) return 32767;
    return static_cast<int16_t>(v);
}

bool is_tag(const char* value, const char* tag){
    return value[0] == tag[0] && value[1] == tag[1] && value[2] == tag[2] && value[3] == tag[3];
}

uint32_t read_u32(std::ifstream& file){
    uint32_t value = 0;
    file.read(reinterpret_cast<char*>(&value), sizeof(value));
    return value;
}

uint16_t read_u16(std::ifstream& file){
    uint16_t value = 0;
    file.read(reinterpret_cast<char*>(&value), sizeof(value));
    return value;
}

bool read_wav(const std::string& filename, std::vector<int16_t>& data, uint32_t& sampleRate) {
    std::ifstream file(filename, std::ios::binary);
    if(!file){
        std::cerr << "Ошибка: не удалось открыть файл.\n";
        return false;
    }

    char riff[4];
    char wave[4];
    uint32_t riffSize = read_u32(file);
    (void)riffSize;

    file.read(riff, 4);
    file.clear();
    file.seekg(0);

    file.read(riff, 4);
    uint32_t totalSize = read_u32(file);
    (void)totalSize;
    file.read(wave, 4);

    if(!file || !is_tag(riff, "RIFF") || !is_tag(wave, "WAVE")) {
        std::cerr << "Ошибка: это не корректный RIFF/WAVE файл.\n";
        return false;
    }

    bool foundFmt = false;
    bool foundData = false;
    uint16_t audioFormat = 0;
    uint16_t channels = 0;
    uint32_t rate = 0;
    uint16_t bits = 0;
    uint16_t blockAlign = 0;
    std::streampos dataPos = 0;
    uint32_t dataSize = 0;

    while (file && !(foundFmt && foundData)) {
        char chunkId[4];
        file.read(chunkId, 4);
        if (!file) break;

        uint32_t chunkSize = read_u32(file);
        if (!file) break;

        std::streampos chunkDataPos = file.tellg();

        if (is_tag(chunkId, "fmt ")) {
            if (chunkSize < 16) {
                std::cerr << "Ошибка: поврежден блок fmt.\n";
                return false;
            }

            audioFormat = read_u16(file);
            channels = read_u16(file);
            rate = read_u32(file);
            uint32_t byteRate = read_u32(file);
            (void)byteRate;
            blockAlign = read_u16(file);
            bits = read_u16(file);

            // Skip any extra fmt bytes.
            file.seekg(chunkDataPos + static_cast<std::streamoff>(chunkSize));
            foundFmt = true;
        } else if (is_tag(chunkId, "data")) {
            dataPos = chunkDataPos;
            dataSize = chunkSize;
            file.seekg(chunkDataPos + static_cast<std::streamoff>(chunkSize));
            foundData = true;
        } else {
            file.seekg(chunkDataPos + static_cast<std::streamoff>(chunkSize));
        }

        // RIFF chunks are word-aligned.
        if (chunkSize % 2 != 0)
            file.seekg(file.tellg() + std::streamoff(1));
    }

    if (!foundFmt || !foundData) {
        std::cerr << "Ошибка: в WAV не найдены блоки fmt и data.\n";
        return false;
    }

    if (audioFormat != 1) {
        std::cerr << "Ошибка: WAV должен содержать несжатый PCM.\n";
        return false;
    }

    if (channels == 0 || channels > 2) {
        std::cerr << "Ошибка: поддерживаются Mono и Stereo WAV.\n";
        return false;
    }

    if (rate == 0 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)) {
        std::cerr << "Ошибка: неподдерживаемая глубина или частота дискретизации.\n";
        return false;
    }

    const uint32_t bytesPerSample = bits / 8;
    const uint32_t frameSize = bytesPerSample * channels;

    if (frameSize == 0 || blockAlign != frameSize ||
        dataSize < frameSize || dataSize % frameSize != 0) {
        std::cerr << "Ошибка: повреждены параметры аудиоданных.\n";
        return false;
    }

    file.clear();
    file.seekg(dataPos);

    std::vector<uint8_t> raw(dataSize);
    file.read(reinterpret_cast<char*>(raw.data()), dataSize);
    if (!file) {
        std::cerr << "Ошибка: не удалось прочитать аудиоданные.\n";
        return false;
    }

    const size_t frames = dataSize / frameSize;
    data.resize(frames);

    auto read_sample = [&](size_t offset) -> int32_t {
        if (bits == 8) {
            // PCM 8-bit WAV is unsigned: 0..255 -> -32768..32767.
            int value = static_cast<int>(raw[offset]) - 128;
            return value * 256;
        }

        if (bits == 16) {
            int16_t value = static_cast<int16_t>(
                static_cast<uint16_t>(raw[offset]) |
                (static_cast<uint16_t>(raw[offset + 1]) << 8));
            return value;
        }

        if (bits == 24) {
            int32_t value =
                static_cast<int32_t>(raw[offset]) |
                (static_cast<int32_t>(raw[offset + 1]) << 8) |
                (static_cast<int32_t>(raw[offset + 2]) << 16);

            if (value & 0x00800000)
                value |= static_cast<int32_t>(0xFF000000);

            return value / 256;
        }

        int32_t value =
            static_cast<int32_t>(raw[offset]) |
            (static_cast<int32_t>(raw[offset + 1]) << 8) |
            (static_cast<int32_t>(raw[offset + 2]) << 16) |
            (static_cast<int32_t>(raw[offset + 3]) << 24);

        return value / 65536;
    };

    for (size_t i = 0; i < frames; ++i) {
        const size_t base = i * frameSize;

        if (channels == 1) {
            data[i] = clamp(read_sample(base));
        } else {
            int left = read_sample(base);
            int right = read_sample(base + bytesPerSample);
            data[i] = clamp((left + right) / 2);
        }
    }

    sampleRate = rate;

    std::cout << "Файл успешно прочитан.\n";
    std::cout << "Исходный формат: " << channels << " канал(а), "
              << bits << " бит, " << rate << " Гц.\n";

    if (channels == 2)
        std::cout << "Stereo автоматически преобразован в Mono.\n";

    return true;
}

bool write_wav(const std::string& filename, const std::vector<int16_t>& data, uint32_t sampleRate) {
    WavHeader header{};

    header.chunkId[0] = 'R';
    header.chunkId[1] = 'I';
    header.chunkId[2] = 'F';
    header.chunkId[3] = 'F';

    header.format[0] = 'W';
    header.format[1] = 'A';
    header.format[2] = 'V';
    header.format[3] = 'E';

    header.subchunk1Id[0] = 'f';
    header.subchunk1Id[1] = 'm';
    header.subchunk1Id[2] = 't';
    header.subchunk1Id[3] = ' ';

    header.subchunk2Id[0] = 'd';
    header.subchunk2Id[1] = 'a';
    header.subchunk2Id[2] = 't';
    header.subchunk2Id[3] = 'a';

    header.subchunk1Size = 16;
    header.audioFormat = 1;
    header.numChannels = 1;
    header.sampleRate = sampleRate;
    header.bitsPerSample = 16;
    header.blockAlign = 2;
    header.byteRate = sampleRate * 2;
    header.subchunk2Size = static_cast<uint32_t>(data.size() * sizeof(int16_t));
    header.chunkSize = 36 + header.subchunk2Size;

    std::ofstream file(filename, std::ios::binary);
    if (!file) {
        std::cerr << "Ошибка: не удалось создать WAV.\n";
        return false;
    }

    file.write(reinterpret_cast<const char*>(&header), sizeof(header));
    file.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size() * sizeof(int16_t)));

    if (!file) {
        std::cerr << "Ошибка записи WAV.\n";
        return false;
    }

    return true;
}

std::vector<int16_t> make_sine(uint32_t rate, double seconds,
                               double freq, double amp) {
    const size_t count = static_cast<size_t>(rate * seconds);
    std::vector<int16_t> data(count);

    constexpr double PI = 3.14159265358979323846;

    for (size_t i = 0; i < count; ++i) {
        double value = 32767.0 * amp * std::sin(2.0 * PI * freq * i / rate);
        data[i] = clamp(static_cast<int>(value));
    }

    return data;
}

std::vector<int16_t> change_volume(const std::vector<int16_t>& data, double coefficient) {
    std::vector<int16_t> result(data.size());
    for (size_t i = 0; i < data.size(); ++i) {
        int value = static_cast<int>(std::lround(data[i] * coefficient));
        result[i] = clamp(value);
    }

    return result;
}

std::pair<std::vector<int16_t>, uint32_t>
decimate(const std::vector<int16_t>& data, uint32_t rate, int N) {
    if (N <= 0 || rate < static_cast<uint32_t>(N)) {
        return {{}, 0};
    }

    std::vector<int16_t> result;
    result.reserve((data.size() + N - 1) / N);

    for (size_t i = 0; i < data.size(); i += static_cast<size_t>(N))
        result.push_back(data[i]);

    return {result, rate / static_cast<uint32_t>(N)};
}

void print_header(const std::string& filename) {
    std::vector<int16_t> data;
    uint32_t rate = 0;

    if (!read_wav(filename, data, rate))
        return;

    std::cout << "\nПосле чтения программа хранит звук как:\n";
    std::cout << "  Каналы: 1 (Mono)\n";
    std::cout << "  Битность: 16 bit\n";
    std::cout << "  Частота: " << rate << " Hz\n";
    std::cout << "  Сэмплов: " << data.size() << "\n";
}

int main() {
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    std::cout << "Лабораторная работа №3. WAV\n\n";
    std::cout << "1 - создать тестовый input.wav\n";
    std::cout << "2 - обработать существующий input.wav\n";
    std::cout << "3 - показать параметры input.wav\n";
    std::cout << "Выберите действие: ";

    int choice = 0;
    std::cin >> choice;

    if (choice == 1) {
        const uint32_t rate = 44100;
        auto data = make_sine(rate, 3.0, 440.0, 0.8);

        if (write_wav("input.wav", data, rate))
            std::cout << "Создан input.wav: 440 Hz, 3 s, Mono, 16 bit.\n";

        return 0;
    }

    if (choice == 2) {
        std::vector<int16_t> data;
        uint32_t rate = 0;

        if (!read_wav("input.wav", data, rate))
            return 1;

        double volume = 1.0;
        int N = 4;

        std::cout << "Введите коэффициент громкости (например 1.0): ";
        std::cin >> volume;

        std::cout << "Введите N для прореживания (например 4): ";
        std::cin >> N;

        auto volumeData = change_volume(data, volume);
        if (!write_wav("volume.wav", volumeData, rate))
            return 1;

        auto [outputData, outputRate] = decimate(volumeData, rate, N);

        if (outputData.empty()) {
            std::cerr << "Ошибка: N должно быть положительным и меньше либо равно частоте дискретизации.\n";
            return 1;
        }

        if (!write_wav("output.wav", outputData, outputRate))
            return 1;

        std::cout << "\nГотово.\n";
        std::cout << "volume.wav: " << rate << " Hz, Mono, 16 bit\n";
        std::cout << "output.wav: " << outputRate << " Hz, Mono, 16 bit\n";
        std::cout << "Сэмплов после прореживания: " << outputData.size() << "\n";

        return 0;
    }

    if (choice == 3) {
        print_header("input.wav");
        return 0;
    }

    std::cout << "Неизвестная команда.\n";
    return 1;
}
