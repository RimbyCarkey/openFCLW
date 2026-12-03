/* Pretrained streaming microWakeWord trial for the right temple. */
#include "wake-word.h"

#include <algorithm>
#include <cstring>
#include <new>
#if defined(__arm__)
#include <sys/reent.h>
#endif
#include "tensorflow/lite/experimental/microfrontend/lib/frontend.h"
#include "tensorflow/lite/experimental/microfrontend/lib/frontend_util.h"
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"
#include "tensorflow/lite/micro/micro_resource_variable.h"

#include "wake-model.inc"

extern "C" {
/* Arm sessions, PCM slices, inferences, peak score, detections, error stage,
 * frontend bytes, interpreter bytes. */
volatile uint32_t physical_wake_word_report[8];
}

namespace {
constexpr unsigned features = 40;
constexpr unsigned warmup_slices = 100;
alignas(16) uint8_t frontend_memory[16384] __attribute__((section(".wake")));
alignas(16) uint8_t variable_memory[2048] __attribute__((section(".wake")));
alignas(16) uint8_t tensor_memory[WAKE_TENSOR_ARENA] __attribute__((section(".wake")));
alignas(tflite::MicroInterpreter) unsigned char interpreter_memory[sizeof(tflite::MicroInterpreter)]
    __attribute__((section(".wake")));
using Resolver = tflite::MicroMutableOpResolver<13>;
alignas(Resolver) unsigned char resolver_memory[sizeof(Resolver)] __attribute__((section(".wake")));

FrontendState frontend;
size_t frontend_used;
tflite::MicroInterpreter *interpreter;
TfLiteTensor *input, *output;
unsigned stride, step, slices, probability_index;
uint8_t probabilities[WAKE_SCORE_WINDOW];

bool configure()
{
    FrontendConfig config = {};
    FrontendFillConfigWithDefaults(&config);
    config.window.size_ms = 30;
    config.window.step_size_ms = WAKE_FEATURE_STEP_MS;
    config.filterbank.num_channels = features;
    config.filterbank.lower_band_limit = 125;
    config.filterbank.upper_band_limit = 7500;
    config.noise_reduction = {10, 0.025f, 0.06f, 0.05f};
    config.pcan_gain_control = {true, 0.95f, 80.0f, 21};
    config.log_scale = {true, 6};
    physical_wake_word_report[5] = 1;
    if (!FrontendPopulateState(&config, &frontend, 16000)) return false;

    physical_wake_word_report[5] = 2;
    auto &ops = *new (resolver_memory) Resolver();
    if (ops.AddCallOnce() != kTfLiteOk || ops.AddVarHandle() != kTfLiteOk
        || ops.AddReshape() != kTfLiteOk || ops.AddReadVariable() != kTfLiteOk
        || ops.AddStridedSlice() != kTfLiteOk || ops.AddConcatenation() != kTfLiteOk
        || ops.AddAssignVariable() != kTfLiteOk || ops.AddConv2D() != kTfLiteOk
        || ops.AddFullyConnected() != kTfLiteOk || ops.AddLogistic() != kTfLiteOk
        || ops.AddQuantize() != kTfLiteOk || ops.AddDepthwiseConv2D() != kTfLiteOk
        || ops.AddSplitV() != kTfLiteOk) return false;

    const auto *model = tflite::GetModel(wake_model);
    auto *allocator = tflite::MicroAllocator::Create(variable_memory, sizeof(variable_memory));
    if (model->version() != TFLITE_SCHEMA_VERSION || !allocator) return false;
    auto *variables = tflite::MicroResourceVariables::Create(allocator, 20);
    if (!variables) return false;
    auto *instance = new (interpreter_memory) tflite::MicroInterpreter(
        model, ops, tensor_memory, sizeof(tensor_memory), variables);
    physical_wake_word_report[5] = 3;
    if (instance->AllocateTensors() != kTfLiteOk) return false;
    input = instance->input(0);
    output = instance->output(0);
    if (!input || !output || input->type != kTfLiteInt8 || output->type != kTfLiteUInt8
        || input->dims->size != 3 || input->dims->data[0] != 1
        || input->dims->data[1] <= 0 || input->dims->data[2] != features
        || output->bytes != 1) return false;

    stride = input->dims->data[1];
    interpreter = instance;
    physical_wake_word_report[6] = frontend_used;
    physical_wake_word_report[7] = interpreter->arena_used_bytes();
    physical_wake_word_report[5] = 0;
    return true;
}
}

extern "C" void *wake_frontend_alloc(size_t bytes)
{
    const size_t aligned = (frontend_used + 15) & ~size_t{15};
    if (bytes > sizeof(frontend_memory) - aligned) return nullptr;
    frontend_used = aligned + bytes;
    return frontend_memory + aligned;
}

extern "C" void *wake_frontend_calloc(size_t count, size_t bytes)
{
    if (bytes && count > sizeof(frontend_memory) / bytes) return nullptr;
    void *data = wake_frontend_alloc(count * bytes);
    if (data) std::memset(data, 0, count * bytes);
    return data;
}

/* The frontend allocates once. Its fixed arena stays with the trial. */
extern "C" void wake_frontend_free(void *) {}

/* Frontend errors are reported by stage, without opening a console. */
extern "C" int wake_frontend_log(const char *, void *) { return 0; }

#if defined(__arm__)
extern "C" {
/* The frontend passes stderr to the quiet logger only on initialization error. */
static struct _reent wake_reent __attribute__((section(".wake")));
extern struct _reent *const wake_no_console = &wake_reent;
int *__errno(void)
{
    static int error_number;
    return &error_number;
}
}
/* All model objects are placement-constructed in static RAM. */
void operator delete(void *, size_t) noexcept { __builtin_trap(); }
#endif

extern "C" bool wake_word_arm()
{
    if (physical_wake_word_report[5] || (!interpreter && !configure())) return false;
    FrontendReset(&frontend);
    step = slices = probability_index = 0;
    std::memset(probabilities, 0, sizeof(probabilities));
    ++physical_wake_word_report[0];
    return true;
}

extern "C" bool wake_word_feed(const int16_t *samples, size_t count)
{
    if (!interpreter || physical_wake_word_report[5]) return false;
    while (count) {
        size_t consumed = 0;
        const auto frame = FrontendProcessSamples(&frontend, samples, count, &consumed);
        if (!consumed || (frame.size && frame.size != features)) {
            physical_wake_word_report[5] = 4;
            return false;
        }
        samples += consumed;
        count -= consumed;
        if (!frame.size) continue;
        ++physical_wake_word_report[1];
        for (unsigned i = 0; i < features; ++i) {
            const int feature = (frame.values[i] * 256 + 333) / 666 - 128;
            input->data.int8[step * features + i] = std::max(-128, std::min(feature, 127));
        }
        ++slices;
        if (++step < stride) continue;
        step = 0;
        if (interpreter->Invoke() != kTfLiteOk) {
            physical_wake_word_report[5] = 5;
            return false;
        }
        ++physical_wake_word_report[2];
        const uint8_t score = output->data.uint8[0];
        if (score > physical_wake_word_report[3]) physical_wake_word_report[3] = score;
        probabilities[probability_index] = score;
        probability_index = (probability_index + 1) % WAKE_SCORE_WINDOW;
        unsigned sum = 0;
        for (uint8_t probability : probabilities) sum += probability;
        if (slices >= warmup_slices && sum > WAKE_SCORE_CUTOFF * WAKE_SCORE_WINDOW) {
            ++physical_wake_word_report[4];
            return true;
        }
    }
    return false;
}
