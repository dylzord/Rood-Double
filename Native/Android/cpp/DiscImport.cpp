#include <jni.h>

#include <expected>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include <nlohmann/json.hpp>

#include "Content/AudioBank.hpp"
#include "Content/AudioStream.hpp"
#include "Content/DataStore.hpp"
#include "Content/Disc.hpp"

namespace {
using namespace VS;
namespace fs = std::filesystem;

template <typename T>
T Read(std::expected<T, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
  return std::move(*result);
}

void Check(std::expected<void, std::string> result) {
  if (!result) throw std::runtime_error(result.error());
}

void Write(const fs::path& path, std::span<const u8> bytes) {
  fs::create_directories(path.parent_path());
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  file.close();
  if (!file) throw std::runtime_error("Could not write " + path.filename().string());
}

void WriteMediaInput(const Content::Disc& disc, const Content::DiscFile& file,
                     const fs::path& input, bool movie) {
  const auto sectors = (static_cast<u64>(file.size) + Content::Disc::SectorData - 1) /
                       Content::Disc::SectorData;
  std::vector<u8> raw(sectors * Content::Disc::SectorRaw);
  Check(disc.ReadRawSectors(file.lba, static_cast<u32>(sectors), raw));
  if (!movie) raw = Read(Content::SelectXaAudioSectors(raw));
  Write(input, raw);
}

std::string String(JNIEnv* env, jstring value) {
  const char* text = env->GetStringUTFChars(value, nullptr);
  if (!text) return {};
  std::string result(text);
  env->ReleaseStringUTFChars(value, text);
  return result;
}

void Extract(JNIEnv* env, jclass importer, const fs::path& bin,
             const fs::path& output, const fs::path& tool) {
  const auto progress = env->GetStaticMethodID(importer, "extractProgress", "(I)V");
  const auto convert = env->GetStaticMethodID(importer, "convertMedia",
      "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Z)Ljava/lang/String;");
  if (!progress || !convert) return;

  const auto disc = Read(Content::Disc::Open(bin));
  if (!disc->Find("SLUS_010.40"))
    throw std::runtime_error("The disc must be Vagrant Story USA (SLUS-01040).");
  std::ofstream manifest(output / Content::DataStore::ManifestName, std::ios::binary);
  manifest << "lba\tsize\tform\tpath\n";
  if (!manifest) throw std::runtime_error("Could not create the asset manifest.");
  auto streams = nlohmann::json::array();
  auto xa = nlohmann::json::array();
  const auto input = output / "media-input.raw";
  const auto tool_path = env->NewStringUTF(tool.string().c_str());
  int last_progress = -1;
  usize position = 0;
  int banks = 0;
  for (const auto& file : disc->Files()) {
    const int percent = static_cast<int>(100 * position++ / disc->Files().size());
    if (percent != last_progress) {
      env->CallStaticVoidMethod(importer, progress, percent);
      if (env->ExceptionCheck()) return;
      last_progress = percent;
    }
    if (file.directory) continue;
    const auto destination = output / "disc" / fs::path(file.path);
    const char* form = "raw";
    if (file.interleaved) {
      const bool movie = file.path.ends_with(".STR");
      form = movie ? "mkv" : "stream";
      if (movie || file.path.ends_with(".XA")) {
        const auto media = movie ? fs::path(destination.string() + ".mkv")
                                 : Content::XaAudioPath(output, file.path);
        fs::create_directories(media.parent_path());
        WriteMediaInput(*disc, file, input, movie);
        const auto source_path = env->NewStringUTF(input.string().c_str());
        const auto media_path = env->NewStringUTF(media.string().c_str());
        const auto error = static_cast<jstring>(env->CallStaticObjectMethod(
            importer, convert, tool_path, source_path, media_path,
            static_cast<jboolean>(movie)));
        env->DeleteLocalRef(source_path);
        env->DeleteLocalRef(media_path);
        if (env->ExceptionCheck()) return;
        if (error) throw std::runtime_error(String(env, error));
        if (!fs::is_regular_file(media) || fs::file_size(media) == 0)
          throw std::runtime_error("Conversion returned no media for " + file.path);
        fs::remove(input);
        if (!movie) {
          xa.push_back({{"source", file.path}, {"lba", file.lba},
                        {"source_bytes", file.size}, {"file", 1}, {"channel", 0},
                        {"sectors_per_second", Content::kXaSectorsPerSecond},
                        {"asset", fs::relative(media, output).generic_string()}});
        }
      }
    } else {
      const auto bytes = Read(disc->ReadFile(file));
      Write(destination, bytes);
      if (file.path.starts_with("SOUND/WAVE") && file.path.ends_with(".DAT") &&
          !(bytes.size() == 1 && bytes[0] == 0)) {
        Check(Content::ExportAudioBank(Read(Content::DecodeAudioBank(bytes)), output));
        ++banks;
      }
      if (file.path.starts_with("EFFECT/") && file.path.ends_with(".P")) {
        for (const auto& source : Read(Content::FindEffectAudioStreams(bytes))) {
          const auto stream = Read(Content::DecodeAudioStream(source.bytes));
          Check(Content::ExportAudioStream(stream, output));
          streams.push_back({{"source", file.path}, {"offset", source.offset},
                             {"bytes", source.bytes.size()}, {"id", stream.info.id}});
        }
      }
    }
    manifest << file.lba << '\t' << file.size << '\t' << form << '\t' << file.path << '\n';
  }
  manifest.close();
  if (!manifest) throw std::runtime_error("Could not finish the asset manifest.");
  if (banks == 0 || streams.empty() || xa.empty() ||
      !fs::is_regular_file(output / "disc/MOV/TITLE.STR.mkv"))
    throw std::runtime_error("Disc extraction is missing a required movie or audio bank.");
  std::ofstream index(output / "audio/streams/index.json");
  index << nlohmann::json{{"version", 1}, {"streams", streams}, {"xa", xa}}.dump(2) << '\n';
  index.close();
  if (!index) throw std::runtime_error("Could not write the audio index.");
}
}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_org_rooddouble_AssetImport_extractDisc(JNIEnv* env, jclass importer,
                                           jstring bin, jstring out, jstring tool) {
  try {
    const auto image = String(env, bin);
    const auto output = String(env, out);
    const auto converter = String(env, tool);
    if (!env->ExceptionCheck()) Extract(env, importer, image, output, converter);
    return nullptr;
  } catch (const std::exception& error) {
    return env->ExceptionCheck() ? nullptr : env->NewStringUTF(error.what());
  }
}
