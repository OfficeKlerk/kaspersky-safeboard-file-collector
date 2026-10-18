#include "FileCollector.h"

#include <algorithm>

void FileCollector::CollectFile(uint32_t fileId, size_t fileSize)
{
    //захватываем мьютекс маппы - ждем, пока уйдут все читатели и писатели из OnNewChunk и GetFile
    std::unique_lock lock(map_mutex);
    auto it = files.try_emplace(fileId);
    if (it.second)
    {
        FileEntry& entry =  it.first->second;
        entry.data = std::make_shared<std::vector<uint8_t>>(fileSize);
        entry.received.resize(fileSize);
    }
}

void FileCollector::OnNewChunk(uint32_t fileId, size_t pos, std::vector<uint8_t>&& chunk)
{
    //цепляемся за мьютекс маппы как читатели
    std::shared_lock map_lock(map_mutex);
    auto it = files.find(fileId);
    if (it == files.end())
    {
        return;
    }

    FileEntry& entry = it->second;

    //если чанк выходит за границы размера файла
    if (pos >= entry.data->size() || entry.data->size() - pos < chunk.size())
    {
        return;
    }

    //помечаем биты, в которые будем писать
    const std::vector<Range> claimed = ClaimMissing(entry, pos, chunk.size());

    //ничего нового - все байты уже есть или их пишут другие потоки
    if (claimed.empty())
    {
        return;
    }

    CopyClaimed(entry, pos, chunk, claimed);
    MarkReady(entry, claimed);
}

//1) под мьютексом бронируем позиции [pos, pos + size): каждую Missing переводим в Writing и запоминаем
//   Writing ставит только один поток, поэтому каждый байт будет писать ровно один поток
//   храним диапазонами, а не отдельными позициями - подряд взятых кусков обычно один-два
std::vector<FileCollector::Range> FileCollector::ClaimMissing(FileEntry& entry, size_t pos, size_t size)
{
    std::vector<Range> claimed;

    std::lock_guard lock(entry.m);
    for (size_t i = pos; i < pos + size; ++i)
    {
        if (entry.received[i] != FileEntry::ByteState::Missing)
        {
            continue;
        }

        entry.received[i] = FileEntry::ByteState::Writing;

        //продолжаем текущий диапазон, если позиция идёт сразу за ним, иначе начинаем новый
        if (!claimed.empty() && claimed.back().second == i)
        {
            ++claimed.back().second;
        }
        else
        {
            claimed.emplace_back(i, i + 1);
        }
    }

    return claimed;
}

//2) без мьютекса копируем байты только в свои позиции
//   не используем received, без мьютекса его могут менять другие потоки. data race нет
void FileCollector::CopyClaimed(FileEntry& entry, size_t pos, const std::vector<uint8_t>& chunk,
                                const std::vector<Range>& claimed)
{
    for (const auto& [begin, end] : claimed)
    {
        //begin и end - позиции в файле, а чанк нумеруется с нуля
        //позиция X в файле - это chunk[X - pos]
        std::copy(chunk.begin() + (begin - pos),
                  chunk.begin() + (end - pos),
                  entry.data->begin() + begin);
    }
}

//3) снова под мьютексом переводим свои позиции в Ready
void FileCollector::MarkReady(FileEntry& entry, const std::vector<Range>& claimed)
{
    std::lock_guard lock(entry.m);
    for (const auto& [begin, end] : claimed)
    {
        for (size_t i = begin; i < end; ++i)
        {
            entry.received[i] = FileEntry::ByteState::Ready;
        }

        entry.receivedBytes += end - begin;
    }
}

size_t FileCollector::ReadFile(uint32_t fileId, size_t pos, std::span<uint8_t> out) const
{
    //цепляемся за мьютекс маппы как читатели
    std::shared_lock map_lock(map_mutex);

    auto it = files.find(fileId);
    if (it == files.end())
    {
        return 0;
    }

    const FileEntry& entry = it->second;

    //1) под мьютексом файла считаем, сколько байт подряд готово, начиная с pos, максимум out.size()
    size_t read_bytes = 0;
    {
        std::lock_guard lock(entry.m);
        for (size_t i = pos; i < entry.data->size() && read_bytes < out.size(); ++i)
        {
            //читаем только непрерывные данные
            if (entry.received[i] != FileEntry::ByteState::Ready)
            {
                break;
            }
            ++read_bytes;
        }
    }

    //нечего читать (в том числе pos за концом файла) - выходим до copy:
    //иначе entry.data->begin() + pos вышел бы за границы вектора, а это UB даже при копировании 0 байт
    if (read_bytes == 0)
    {
        return 0;
    }

    //2) без мьютекса копируем: Ready байты больше никто не пишет,
    //а мьютекс выше гарантирует, что мы видим их уже записанными
    std::copy(entry.data->begin() + pos,
              entry.data->begin() + pos + read_bytes,
              out.begin());

    return read_bytes;
}


std::shared_ptr<const std::vector<uint8_t>> FileCollector::GetFile(uint32_t fileId) const
{
    //цепляемся за мьютекс маппы как читатели
    std::shared_lock map_lock(map_mutex);

    auto it = files.find(fileId);
    if (it == files.end())
    {
        return nullptr;
    }

    const FileEntry& entry = it->second;

    //захват мьютекса - если второй поток одновременно делает onNewChunk, может быть data race
    std::lock_guard lock(entry.m);
    if (entry.data->size() == entry.receivedBytes)
    {
        return entry.data;
    }

    return nullptr;
}

