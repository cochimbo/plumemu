#include "ym2610.h"

#include <algorithm>

#include "ymfm_opn.h"

namespace plumneo {

namespace {

// ymfm's YM2610 with the channels that can be muted one by one: its own generate() and
// clock_fm_and_adpcm(), with masks.
class Chip : public ymfm::ym2610 {
public:
    using ymfm::ym2610::ym2610;

    void generateMasked(output_data* output, uint32_t muted) {
        if (m_ssg_resampler.sampindex() % m_fm_samples_per_output == 0) clock(muted);
        output->data[0] = m_last_fm.data[0];
        output->data[1] = m_last_fm.data[1];
        m_ssg_resampler.resample(output, 1);
        if (muted & 0x10) output->data[2] = 0;
    }

private:
    void clock(uint32_t muted) {
        const uint32_t envCounter = m_fm.clock(m_fm_mask);
        if (ymfm::bitfield(envCounter, 0, 2) == 0) m_eos_status |= m_adpcm_a.clock(0x3f);
        m_adpcm_b.clock();
        const uint8_t liveEos = (m_adpcm_b.status() & ymfm::adpcm_b_channel::STATUS_EOS) != 0 ? 0x40 : 0x00;
        if (((liveEos ^ m_eos_status) & 0x40) != 0) m_eos_status = (m_eos_status & ~0xc0) | liveEos | (liveEos << 1);
        // The four FM channels are 1, 2, 4 and 5 of the OPN's six (mask 0x36).
        uint32_t fm = m_fm_mask;
        static constexpr int kFm[4] = {1, 2, 4, 5};
        for (int i = 0; i < 4; ++i)
            if (muted & (1u << i)) fm &= ~(1u << kFm[i]);
        m_fm.output(m_last_fm.clear(), 1, 32767, fm);
        if (!(muted & 0x20)) m_adpcm_a.output(m_last_fm, 0x3f);
        if (!(muted & 0x40)) m_adpcm_b.output(m_last_fm, 1);
        m_last_fm.clamp16();
    }
};

}  // namespace

struct Ym2610::Impl : public ymfm::ymfm_interface {
    explicit Impl(Ym2610& owner) : owner_(owner) { chip.set_fidelity(ymfm::OPN_FIDELITY_MIN); }
    Ym2610& owner_;
    Chip chip{*this};
    std::array<int32_t, 2> timer{-1, -1};  // chip clocks left, -1 = stopped
    int32_t busy = 0;
    int32_t sub = 0;  // chip clocks since the last sample, when a port is accessed
    bool irq = false;

    void ymfm_set_timer(uint32_t tnum, int32_t duration) override {
        if (tnum < 2) timer[tnum] = duration;
    }
    void ymfm_set_busy_end(uint32_t clocks) override { busy = static_cast<int32_t>(clocks) + sub; }
    bool ymfm_is_busy() override { return busy > sub; }
    void ymfm_update_irq(bool asserted) override {
        irq = asserted;
        if (owner_.onIrq) owner_.onIrq(asserted);
    }
    uint8_t ymfm_external_read(ymfm::access_class type, uint32_t address) override {
        const std::vector<uint8_t>* rom = type == ymfm::ACCESS_ADPCM_A ? owner_.romA_ : owner_.romB_;
        if (type == ymfm::ACCESS_ADPCM_B && (!rom || rom->empty())) rom = owner_.romA_;
        if (!rom || rom->empty()) return 0;
        return (*rom)[address % rom->size()];
    }

    void advance(int32_t clocks) {
        busy = std::max(0, busy - clocks);
        for (uint32_t t = 0; t < 2; ++t) {
            if (timer[t] < 0) continue;
            timer[t] -= clocks;
            if (timer[t] <= 0) {
                timer[t] = -1;
                m_engine->engine_timer_expired(t);  // may re-arm it through ymfm_set_timer
            }
        }
    }
};

Ym2610::Ym2610() : impl_(std::make_unique<Impl>(*this)) { reset(); }

Ym2610::~Ym2610() = default;

void Ym2610::reset() {
    impl_->chip.reset();
    impl_->timer = {-1, -1};
    impl_->busy = 0;
    regs_.fill(0);
    address_.fill(0);
}

void Ym2610::produce(int32_t l, int32_t r) {
    // Linear interpolation from the chip's 55.5 kHz to the output rate.
    const double step = kClockHz / kClocksPerSample / outRate_;
    while (phase_ < 1.0) {
        const int32_t ol = static_cast<int32_t>(prevL_ + (l - prevL_) * phase_);
        const int32_t orr = static_cast<int32_t>(prevR_ + (r - prevR_) * phase_);
        out_.push_back(static_cast<int16_t>(std::clamp<int32_t>(ol, -32768, 32767)));
        out_.push_back(static_cast<int16_t>(std::clamp<int32_t>(orr, -32768, 32767)));
        phase_ += step;
    }
    phase_ -= 1.0;
    prevL_ = l;
    prevR_ = r;
}

void Ym2610::runUntil(uint64_t clocks) {
    if (clocks > now_) now_ = clocks;
    while (position_ + kClocksPerSample <= now_) {
        position_ += kClocksPerSample;
        ymfm::ym2610::output_data o;
        impl_->chip.generateMasked(&o, muted_);
        impl_->advance(kClocksPerSample);
        // MAME's mix: the FM and ADPCM at 0.98 of full, the SSG (mono) at 0.28.
        const int32_t ssg = o.data[2] * 28 / 100;
        produce(o.data[0] * 98 / 100 + ssg, o.data[1] * 98 / 100 + ssg);
    }
}

void Ym2610::write(int offset, uint8_t value) {
    const int port = (offset >> 1) & 1;
    if (!(offset & 1)) address_[static_cast<size_t>(port)] = value;
    else regs_[static_cast<size_t>(port * 0x100 + address_[static_cast<size_t>(port)])] = value;
    impl_->sub = static_cast<int32_t>(now_ - position_);
    impl_->chip.write(static_cast<uint32_t>(offset & 3), value);
    if ((offset & 1) && onWrite) onWrite(port, address_[static_cast<size_t>(port)], value);
}

uint8_t Ym2610::read(int offset) {
    impl_->sub = static_cast<int32_t>(now_ - position_);
    return impl_->chip.read(static_cast<uint32_t>(offset & 3));
}

void Ym2610::saveState(std::vector<uint8_t>& out) {
    ymfm::ymfm_saved_state st(out, true);
    impl_->chip.save_restore(st);
    for (auto& t : impl_->timer) st.save_restore(t);
    st.save_restore(impl_->busy);
    st.save_restore(impl_->irq);
}

bool Ym2610::loadState(const std::vector<uint8_t>& in) {
    std::vector<uint8_t> current;
    saveState(current);
    if (current.size() != in.size()) return false;  // another ymfm version or garbage
    std::vector<uint8_t> copy = in;
    ymfm::ymfm_saved_state st(copy, false);
    impl_->chip.save_restore(st);
    for (auto& t : impl_->timer) st.save_restore(t);
    st.save_restore(impl_->busy);
    st.save_restore(impl_->irq);
    impl_->chip.invalidate_caches();
    if (onIrq) onIrq(impl_->irq);
    return true;
}

}  // namespace plumneo
