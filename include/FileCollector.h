#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <span>

class FileCollector
{
public:
    //подготовить файл к сборке
    void CollectFile(uint32_t fileId, size_t fileSize);

    //добавить чанк по ключу fileId
    void OnNewChunk(
        uint32_t fileId,
        size_t pos,
        std::vector<uint8_t>&& chunk);


    //получить неполный файл в буфер out
    size_t ReadFile(uint32_t fileId, size_t pos, std::span<uint8_t> out) const;

    //получить полный собранный файл. получаем копию умного указателя
    std::shared_ptr<const std::vector<uint8_t>> GetFile(uint32_t fileId) const;

private:
    //сущность файла
    struct FileEntry
    {
        //состояние байта
        enum class ByteState : uint8_t
        {
            Missing,   //байт ещё не пришёл
            Writing,   //какой-то поток сейчас его пишет
            Ready      //байт записан и больше не меняется
        };

        //собирающийся файл. храним через shared_ptr, чтобы можно было отдать через GetFile
        //чтобы данные не протухли, даже если data удалят из маппы
        std::shared_ptr<std::vector<uint8_t>> data;

        std::vector<ByteState> received;
        size_t receivedBytes = 0;         //кол-во записанных байтов
        mutable std::mutex m;             //у каждого файла свой мьютекс, его меняем даже в const методе
    };

    //диапазон позиций файла [begin, end)
    using Range = std::pair<size_t, size_t>;

    //Вспомогательные функции для OnNewChunk:
    //1) под мьютексом файла: Missing -> Writing, возвращает забронированные этим потоком диапазоны
    static std::vector<Range> ClaimMissing(FileEntry& entry, size_t pos, size_t size);

    //2) без мьютекса: копирует байты чанка в забронированные позиции
    static void CopyClaimed(FileEntry& entry, size_t pos, const std::vector<uint8_t>& chunk,
                            const std::vector<Range>& claimed);

    //3) под мьютексом файла: Writing -> Ready, обновляет receivedBytes
    static void MarkReady(FileEntry& entry, const std::vector<Range>& claimed);

    std::unordered_map<uint32_t, FileEntry> files;

    //мьютекс для маппы - чтобы защищать ее от разных потоков
    //он shared - в collect мы делаем exclusive доступ, в OnNewChunk, ReadFile и GetFile - shared
    mutable std::shared_mutex map_mutex;
};
