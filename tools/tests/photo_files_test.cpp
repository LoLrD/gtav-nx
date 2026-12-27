#include "gtav/photos/gtav_photo_files.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace gtav::photos;

namespace {

int failures = 0;

void Check(bool ok, const char* what) {
  if (ok) return;
  std::printf("FAIL: %s\n", what);
  ++failures;
}

std::vector<uint8_t> Jpeg(uint32_t width, uint32_t height, size_t size, uint8_t frame = 0xC0) {
  std::vector<uint8_t> jpeg{0xFF, 0xD8, 0xFF, 0xE0, 0, 4, 1, 2, 0xFF, frame, 0, 11, 8, uint8_t(height >> 8), uint8_t(height),
                            uint8_t(width >> 8), uint8_t(width), 3, 0, 0, 0};
  jpeg.resize(size - 2, 0x55);
  jpeg.insert(jpeg.end(), {0xFF, 0xD9});
  return jpeg;
}

void Put(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }

void Put(const fs::path& path, const std::vector<uint8_t>& bytes) {
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
}

size_t FilesIn(const fs::path& folder) {
  return size_t(std::distance(fs::directory_iterator(folder), fs::directory_iterator()));
}

Details About(int64_t taken) {
  return {"Vespucci \"Beach\"", "", R"({"loc":{"x":-1234.5,"y":2.25,"z":30.0},"area":"BEACH","sid":18446744073709551615,"meme":false})", taken};
}

}  // namespace

int main(int, char** arguments) {
  const fs::path folder = fs::path(arguments[1]) / "photos";
  const std::vector<uint8_t> good = Jpeg(640, 360, 60000);

  Check(IsPhotoJpeg(good), "a 640x360 JPEG is taken");
  Check(!IsPhotoJpeg(Jpeg(1280, 720, 60000)), "another size is not");
  Check(!IsPhotoJpeg(Jpeg(640, 360, kLargestJpeg + 1)), "a JPEG over the game's buffer is not");
  Check(!IsPhotoJpeg(Jpeg(640, 360, 60000, 0xC2)), "a progressive JPEG is not");
  Check(!IsPhotoJpeg({good.data(), good.size() - 100}), "a cut JPEG is not");
  Check(!IsPhotoJpeg({}), "an empty file is not");

  setenv("TZ", "UTC-5", 1);
  tzset();
  Check(LocalSeconds(1798364967) == 1798364967 + 5 * 3600, "the time shown is the local one");

  Details foreign;
  std::string letters;
  for (int i = 0; i < 200; ++i) letters += "\u0416";
  Check(ParseDetails(R"({"title":")" + letters + R"(","description":"a\u0001\nb\u0000c","taken":1,"data":{}})", foreign), "a long title is taken");
  Check(foreign.title == letters.substr(0, 78), "and cut to the 39 letters the game has room for");
  Check(foreign.description == "a  b c", "control characters become spaces");
  Check(!ParseDetails("{\"title\":\"\xFF\",\"description\":\"\",\"taken\":1,\"data\":{}}", foreign), "broken UTF-8 is refused");

  Check(ListPhotos(folder).empty(), "no folder: no photos");
  Check(WritePhoto(folder, About(1000), good) == Result::kDone, "the first photo is written");
  Check(WritePhoto(folder, About(1000), good) == Result::kDone, "a second in the same second too");
  Check(WritePhoto(folder, About(2000), good) == Result::kDone, "a third");
  Check(FilesIn(folder) == 6, "two files a photo, nothing left behind");
  std::vector<Photo> photos = ListPhotos(folder);
  Check(photos.size() == 3 && photos[0].details.taken == 2000, "all listed, the newest first");
  Check(photos[0].details.title == About(0).title, "the title comes back");
  Check(photos[0].details.data.find("18446744073709551615") != std::string::npos, "a 64-bit number comes back whole");
  Check(photos[0].details.data.find("-1234.5") != std::string::npos, "a place comes back");
  Check(ReadPhoto(folder, photos[0].name) == good, "the JPEG comes back byte for byte");

  std::vector<uint8_t> buffer = good;
  buffer.resize(0x20000, 0xFF);
  buffer[buffer.size() - 1] = 0xD9;
  Check(JpegIn(buffer).size() == good.size(), "a JPEG ends where it says, not where the buffer does");
  Check(JpegIn(std::vector<uint8_t>(0x20000, 0)).empty() && JpegIn({}).empty(), "a buffer without a JPEG has none");
  const fs::path memes = fs::path(arguments[1]) / "memes";
  Check(WritePhoto(memes, About(1), buffer) == Result::kDone, "a photo is saved from a larger buffer");
  Check(ReadPhoto(memes, ListPhotos(memes)[0].name) == good, "without what follows it");

  Details changed = photos[1].details;
  changed.title = "\u041f\u043b\u044f\u0436 ~r~ \"\\";
  changed.taken = 7;
  Check(ChangeDetails(folder, photos[1].name, changed) == Result::kDone, "a title is changed");
  Check(ListPhotos(folder)[1].details.title == changed.title, "and read back");
  Check(ListPhotos(folder)[1].details.taken == 1000, "the time it was taken stays");
  Details cut = changed;
  cut.title = letters.substr(0, 77);
  Check(ChangeDetails(folder, photos[1].name, cut) == Result::kDone, "a title the game cut inside a letter is written");
  Check(ListPhotos(folder)[1].details.title.starts_with(letters.substr(0, 76)), "and read back");
  Check(RemovePhoto(folder, photos[0].name) == Result::kDone, "a photo is deleted");
  Check(ListPhotos(folder).size() == 2 && FilesIn(folder) == 4, "with both its files");

  const std::string about = R"({"title":"a","description":"","taken":5,"data":{}})";
  Put(folder / "holiday.jpg", good);
  Put(folder / "broken.jpg", good);
  Put(folder / "broken.json", about.substr(0, 20));
  Put(folder / "big.jpg", Jpeg(1280, 720, 60000));
  Put(folder / "big.json", about);
  Put(folder / "cut.jpg", std::vector<uint8_t>(good.begin(), good.end() - 9));
  Put(folder / "cut.json", about);
  Put(folder / "no title.jpg", good);
  Put(folder / "no title.json", about);
  Put(folder / "wrong.jpg", good);
  Put(folder / "wrong.json", std::string(R"({"title":1,"description":"","taken":5,"data":{}})"));
  Put(folder / "notes.txt", about);
  Check(ListPhotos(folder).size() == 2, "foreign and broken files are skipped");
  Check(ReadPhoto(folder, "cut").empty(), "a cut JPEG is not read");
  Check(fs::exists(folder / "holiday.jpg") && fs::exists(folder / "notes.txt"), "foreign files stay");

  Put(folder / "moved.jpg", good);
  Put(folder / "moved.json.new", about);
  Put(folder / "half.jpg.new", good);
  Check(ListPhotos(folder).size() == 3 && fs::exists(folder / "moved.json"), "a change cut short is finished");
  Check(!fs::exists(folder / "half.jpg.new"), "a photo cut short is cleaned up");

  for (int64_t taken = 3000; ListPhotos(folder).size() < kMostPhotos; ++taken) WritePhoto(folder, About(taken), good);
  Check(WritePhoto(folder, About(9000), good) == Result::kFull, "the 97th is refused");
  Check(ListPhotos(folder).size() == kMostPhotos, "and nothing is deleted for it");

  const fs::path blocked = fs::path(arguments[1]) / "blocked";
  Put(blocked, about);
  Check(WritePhoto(blocked, About(1), good) == Result::kFailed, "a file in the folder's place: refused, no crash");

  std::printf("photo_files_test: %s\n", failures ? "FAILED" : "PASS");
  return failures != 0;
}
