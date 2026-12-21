#pragma once

#include <clap/helpers/plugin.hh>
#include <clap/helpers/event-list.hh>
#include <clap/ext/audio-ports.h>
#include <clap/ext/note-ports.h>
#include <clap/ext/preset-load.h>
#include <aap/core/host/plugin-instance.h>
#include <aap/core/host/plugin-host.h>
#include <aap/ext/parameters.h>
#include <aap/ext/presets.h>
#include <aap/ext/gui.h>
#include <aap/ext/latency.h>
#include <aap/ext/offline-rendering.h>
#include <aap/ext/tail.h>
#include "buffer_bridge.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// The state of a plugin UI preferred size query, shared with its worker thread (which may
// outlive the plugin).
struct AapClapGuiSizeQuery {
    std::mutex         mutex;
    const clap_host_t* host{nullptr};  // null once the plugin is destroyed
    bool               done{false};
    bool               applied{false};
    int32_t            width{0};
    int32_t            height{0};
};

class AapClapPlugin final : public clap::helpers::Plugin<
    clap::helpers::MisbehaviourHandler::Ignore,
    clap::helpers::CheckingLevel::Maximal> {
public:
    AapClapPlugin(const clap_plugin_descriptor_t* desc,
                  const clap_host_t*               host,
                  aap::RemotePluginInstance*        instance,
                  aap::PluginClient*                client);
    ~AapClapPlugin() override;

    static AapClapPlugin& fromPlugin(const clap_plugin_t* p) {
        return static_cast<AapClapPlugin&>(from(p));
    }
    aap::RemotePluginInstance& instance() { return *_instance; }

    // AAP_CLAP_EXT_GUI_VIEWPORT
    bool configureGuiViewport(uint32_t viewport_width, uint32_t viewport_height,
                              uint32_t content_width, uint32_t content_height,
                              uint32_t scroll_x, uint32_t scroll_y) noexcept {
        return guiConfigureViewport(viewport_width, viewport_height, content_width, content_height,
                                    scroll_x, scroll_y);
    }

protected:
    // clap_plugin lifecycle
    bool init() noexcept override;
    bool activate(double sample_rate,
                  uint32_t min_frames,
                  uint32_t max_frames) noexcept override;
    void deactivate() noexcept override;
    void onMainThread() noexcept override;
    bool startProcessing() noexcept override { return true; }
    void stopProcessing() noexcept override {}
    void reset() noexcept override {}
    clap_process_status process(const clap_process_t* p) noexcept override;

    // clap_plugin_audio_ports
    bool implementsAudioPorts() const noexcept override {
        return !_ports.audio_in.empty() || !_ports.audio_out.empty();
    }
    uint32_t audioPortsCount(bool isInput) const noexcept override;
    bool audioPortsInfo(uint32_t index, bool isInput,
                        clap_audio_port_info* info) const noexcept override;

    bool implementsAudioPortsActivation() const noexcept override { return _instance->isBusMode(); }
    bool audioPortsActivationSetActive(bool is_input, uint32_t port_index,
                                       bool is_active, uint32_t sample_size) noexcept override;

    bool implementsConfigurableAudioPorts() const noexcept override { return _instance->isBusMode(); }
    bool configurableAudioPortsCanApplyConfiguration(const clap_audio_port_configuration_request* requests,
                                                     uint32_t request_count) const noexcept override;
    bool configurableAudioPortsApplyConfiguration(const clap_audio_port_configuration_request* requests,
                                                  uint32_t request_count) noexcept override;

    // clap_plugin_note_ports
    bool implementsNotePorts() const noexcept override {
        return _ports.midi_in >= 0 || _ports.midi_out >= 0;
    }
    uint32_t notePortsCount(bool isInput) const noexcept override;
    bool notePortsInfo(uint32_t index, bool isInput,
                       clap_note_port_info* info) const noexcept override;

    // clap_plugin_params
    bool implementsParams() const noexcept override {
        // A plugin with the parameters extension may publish parameters later.
        return _instance->getNumParameters() > 0 ||
               _instance->getPluginInformation()->hasExtension(AAP_PARAMETERS_EXTENSION_URI);
    }
    uint32_t paramsCount() const noexcept override;
    bool paramsInfo(uint32_t paramIndex, clap_param_info* info) const noexcept override;
    bool paramsValue(clap_id paramId, double* value) noexcept override;
    bool paramsValueToText(clap_id paramId, double value,
                           char* display, uint32_t size) noexcept override;
    bool paramsTextToValue(clap_id paramId, const char* display,
                           double* value) noexcept override;
    void paramsFlush(const clap_input_events*  in,
                     const clap_output_events* out) noexcept override;

    // clap_plugin_latency
    bool implementsLatency() const noexcept override {
        return _instance->getPluginInformation()->hasExtension(AAP_LATENCY_EXTENSION_URI);
    }
    uint32_t latencyGet() const noexcept override { return _latency.load(); }

    // clap_plugin_tail
    bool implementsTail() const noexcept override {
        return _instance->getPluginInformation()->hasExtension(AAP_TAIL_EXTENSION_URI);
    }
    uint32_t tailGet() const noexcept override { return _tail_state->samples.load(); }

    bool implementsRender() const noexcept override {
        return _instance->getPluginInformation()->hasExtension(AAP_OFFLINE_RENDERING_EXTENSION_URI);
    }
    bool renderHasHardRealtimeRequirement() noexcept override;
    bool renderSetMode(clap_plugin_render_mode mode) noexcept override;

    // clap_plugin_state
    bool implementsState() const noexcept override;
    bool stateSave(const clap_ostream* stream) noexcept override;
    bool stateLoad(const clap_istream* stream) noexcept override;

    // clap_plugin_preset_load
    bool implementsPresetLoad() const noexcept override;
    bool presetLoadFromLocation(uint32_t location_kind,
                                const char* location,
                                const char* load_key) noexcept override;

    // clap_plugin_gui
    bool implementsGui() const noexcept override;
    bool guiIsApiSupported(const char* api, bool isFloating) noexcept override;
    bool guiGetPreferredApi(const char** api, bool* is_floating) noexcept override;
    bool guiCreate(const char* api, bool isFloating) noexcept override;
    void guiDestroy() noexcept override;
    bool guiSetScale(double) noexcept override { return false; }
    bool guiGetSize(uint32_t* width, uint32_t* height) noexcept override;
    bool guiCanResize() const noexcept override { return _gui_created; }
    bool guiGetResizeHints(clap_gui_resize_hints_t* hints) noexcept override;
    bool guiAdjustSize(uint32_t* width, uint32_t* height) noexcept override;
    bool guiSetSize(uint32_t width, uint32_t height) noexcept override;
    bool guiSetParent(const clap_window* window) noexcept override;
    bool guiSetTransient(const clap_window*) noexcept override { return false; }
    void guiSuggestTitle(const char*) noexcept override {}
    bool guiShow() noexcept override;
    bool guiHide() noexcept override;

    // AAP_CLAP_EXT_GUI_VIEWPORT and other extensions clap-helpers does not know.
    const void* extension(const char* id) noexcept override;

private:
    aap::RemotePluginInstance* _instance;
    aap::PluginClient*         _client;

    // Port layout built from PluginInformation in init()
    buffer_bridge::PortLayout _ports;

    // Parameter cache built from the instance's published parameters in init(),
    // and rebuilt on the main thread when the plugin refreshes its parameter metadata.
    std::vector<aap_parameter_info_t> _param_cache;
    std::vector<double>               _param_values;

    // Persistent UMP buffer: avoids per-process heap allocation.
    // Holds converted UMP bytes before handing to addEventUmpInput().
    std::vector<uint8_t> _ump_scratch;

    // GUI state
    bool     _gui_created{false};
    bool     _gui_connected{false};  // connectRemoteNativeView already called
    // The plugin UI content size (its preferred size, or what the host set), and the viewport.
    uint32_t _gui_content_width{0};
    uint32_t _gui_content_height{0};
    uint32_t _gui_viewport_width{0};
    uint32_t _gui_viewport_height{0};
    uint32_t _gui_scroll_x{0};
    uint32_t _gui_scroll_y{0};
    // The plugin UI preferred size is queried on a worker thread, because the query waits for a
    // service binding that Android delivers on the main thread. The result is applied on the
    // main thread (onMainThread()), which asks the host to resize (clap_host_gui.request_resize).
    std::shared_ptr<AapClapGuiSizeQuery> _gui_size_query;
    void     guiStartSizeQuery() noexcept;
    void     guiApplySizeQuery() noexcept;
    bool     guiConfigureViewport(uint32_t viewport_width, uint32_t viewport_height,
                                  uint32_t content_width, uint32_t content_height,
                                  uint32_t scroll_x, uint32_t scroll_y) noexcept;
    void     guiApplyViewport() noexcept;

    // The configuration that the instance was last prepared with.
    int32_t _prepared_max_frames{0};
    int32_t _prepared_sample_rate{0};

    // AAP_BUSES_CHANGED_* from the plugin, applied on the main thread when deactivated.
    std::atomic<uint32_t> _pending_bus_changes{0};
    // Set when the plugin published new parameter metadata, applied on the main thread.
    std::atomic<bool> _pending_param_changes{false};

    // The latency that CLAP hosts read; it is queried in activate(), as CLAP lets it change there.
    std::atomic<uint32_t> _latency{0};
    // Set by the plugin's latency notification, applied on the main thread.
    std::atomic<bool> _pending_latency_change{false};
    // The C struct comes first so that the notification can recover the plugin from it.
    struct LatencyHostExtension {
        aap_latency_host_extension_t ext;
        AapClapPlugin*               owner;
    } _latency_host_extension{};
    static void notifyLatencyChanged(aap_latency_host_extension_t* ext, AndroidAudioPluginHost* host);
    uint32_t queryLatency();
    void     applyLatencyChange();

    // The tail that CLAP hosts read, in samples (INT32_MAX or more is infinite). Shared with
    // asynchronous tail queries, which may outlive the plugin.
    struct TailState {
        std::atomic<uint32_t> samples{0};
        std::atomic<double>   sample_rate{0};
        // Set when the tail changed, reported to the host from process() (CLAP: audio thread).
        std::atomic<bool>     changed{false};
        void update(double seconds);
    };
    std::shared_ptr<TailState> _tail_state{std::make_shared<TailState>()};
    // Set by the plugin's tail notification, applied on the main thread.
    std::atomic<bool> _pending_tail_change{false};
    // The C struct comes first so that the notification can recover the plugin from it.
    struct TailHostExtension {
        aap_tail_host_extension_t ext;
        AapClapPlugin*            owner;
    } _tail_host_extension{};
    static void notifyTailLengthChanged(aap_tail_host_extension_t* ext, AndroidAudioPluginHost* host);
    void     refreshTailLength();
    void     applyTailChange();

    clap_plugin_render_mode _render_mode{CLAP_RENDER_REALTIME};
    bool _realtime_processing_required{false};
    void updateRealtimeRequirement();

    // Helpers
    std::vector<aap_parameter_info_t> buildParameterCache();
    void    applyParameterChanges();
    void    applyBusChanges();
    void    enableAllAudioBuses();
    bool    createLayoutRequest(const clap_audio_port_configuration_request* requests, uint32_t request_count,
                                aap_bus_layout_request_t& layout_request) const;
    int32_t paramIndexById(clap_id id) const;
    bool    updateParamValue(clap_id id, double value);
    void    injectInputEvents(const clap_input_events* in);
    void    drainOutputEvents(const clap_output_events* out);
};
