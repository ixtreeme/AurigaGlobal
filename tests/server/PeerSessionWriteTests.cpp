#include "TestTls.h"

#include <Core/peer_session.h>
#include <Core/tls.h>

#include <atomic>
#include <chrono>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using tcp = boost::asio::ip::tcp;
namespace ssl = boost::asio::ssl;

namespace {
int checks = 0;
bool isolateSmallWritePolicy = true;
void Check(bool value, const char* why)
{
    ++checks;
    if (!value) throw std::runtime_error(why);
}

class Session final : public PeerSession
{
public:
    void Accept(tcp::socket&& socket, auriga::net::TlsServerContext* tls)
    {
        // Isolate the completion/tick handoff from TCP's small-write policy.
        if (isolateSmallWritePolicy) socket.set_option(tcp::no_delay(true));
        if (tls) AttachTlsSocket(std::move(socket), *tls);
        else AttachSocket(std::move(socket));
        CreateBuffers(65536, 4 * 1024 * 1024);
        StartRead();
        gone = false;
    }
    void Send(const void* data, int bytes) { QueueOutput(data, bytes); }
    void Flush() { StartWrite(); }
    void Close()
    {
        if (!gone) { gone = true; DestroySession(); }
    }
    void Reuse() { ResetSession(); }
    bool gone = false;
    std::size_t written = 0;
    std::size_t received = 0;
    int outputs = 0;
    bool wrongThread = false;
    std::string followup;
private:
    void OnInput() override
    {
        wrongThread |= !auriga::net::IsGameThread();
        const auto bytes = buffer_size(m_lpInputBuffer);
        received += bytes;
        buffer_read_proceed(m_lpInputBuffer, static_cast<int>(bytes));
    }
    void OnPeerGone() override
    {
        wrongThread |= !auriga::net::IsGameThread();
        Close();
    }
    void OnBytesWritten(std::size_t bytes) override
    {
        wrongThread |= !auriga::net::IsGameThread();
        written += bytes;
    }
    void OnOutput() override
    {
        wrongThread |= !auriga::net::IsGameThread();
        ++outputs;
        if (!followup.empty()) {
            auto next = std::move(followup);
            followup.clear();
            Send(next.data(), static_cast<int>(next.size()));
        }
    }
};

template<class Predicate>
void PumpUntil(Predicate done)
{
    const auto deadline = std::chrono::steady_clock::now() + 6s;
    while (!done() && std::chrono::steady_clock::now() < deadline) {
        auriga::net::DrainCompletions();
        std::this_thread::sleep_for(1ms);
    }
    Check(done(), "session did not finish within its deadline");
}

long long NowNs()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Result { double receiveMs; double submitMs; int writes; };

Result Burst(Session& session, auriga::net::TlsServerContext* tls, const test_tls::Pem& pem,
             int blocks, int blockBytes, bool pauseGame, bool callbackWrite = false)
{
    tcp::acceptor acceptor(auriga::net::Io(), tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0));
    const auto port = acceptor.local_endpoint().port();
    std::string payload(static_cast<std::size_t>(blocks) * blockBytes, '\0');
    for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 31 + 7) % 251);
    const std::string suffix = callbackWrite ? "completion followup" : "";
    std::string received(payload.size() + suffix.size(), '\0');
    std::atomic<bool> ready{false}, receivedDone{false}, allowClose{false}, done{false};
    std::atomic<long long> receivedAt{0};
    std::exception_ptr failure;
    const auto writtenBefore = session.written;
    const int outputsBefore = session.outputs;
    std::thread client([&] {
        try {
            boost::asio::io_context io;
            const auto read = [&](auto& stream) {
                ready = true;
                test_tls::Expect(test_tls::Within(io, [&](test_tls::Done complete) {
                    boost::asio::async_read(stream, boost::asio::buffer(received), test_tls::Transfer(complete));
                }), "burst read");
                receivedAt = NowNs();
                receivedDone = true;
                // Keep the connection alive until the game thread accounts
                // for successful writes. An EOF may intentionally suppress
                // later callbacks after teardown; it is not a lost write.
                const auto deadline = std::chrono::steady_clock::now() + 6s;
                while (!allowClose && std::chrono::steady_clock::now() < deadline)
                    std::this_thread::sleep_for(1ms);
            };
            if (tls) {
                ssl::context context(ssl::context::tls_client);
                context.set_verify_mode(ssl::verify_peer);
                context.add_certificate_authority(boost::asio::buffer(pem.cert));
                ssl::stream<tcp::socket> stream(io, context);
                stream.next_layer().connect({boost::asio::ip::make_address("127.0.0.1"), port});
                stream.next_layer().set_option(tcp::no_delay(true));
                test_tls::Expect(test_tls::Within(io, [&](test_tls::Done complete) {
                    stream.async_handshake(ssl::stream_base::client, complete);
                }), "burst handshake");
                read(stream);
                boost::system::error_code ignored;
                stream.lowest_layer().close(ignored);
            } else {
                tcp::socket stream(io);
                stream.connect({boost::asio::ip::make_address("127.0.0.1"), port});
                stream.set_option(tcp::no_delay(true));
                read(stream);
                boost::system::error_code ignored;
                stream.close(ignored);
            }
        } catch (...) { failure = std::current_exception(); }
        done = true;
    });
    tcp::socket accepted(auriga::net::Io());
    acceptor.accept(accepted);
    session.Accept(std::move(accepted), tls);
    // On failure, join the bounded client before allowing session destruction.
    try {
        PumpUntil([&] { return done.load() || (ready.load() && (!tls || session.IsTlsReady())); });
        if (done.load() && failure) std::rethrow_exception(failure);
        session.followup = suffix;
        const auto submittedAt = NowNs();
        for (int i = 0; i < blocks; ++i) {
            // Caller memory can be reused as soon as Send returns.
            auto temporary = payload.substr(static_cast<std::size_t>(i) * blockBytes, blockBytes);
            session.Send(temporary.data(), blockBytes);
            temporary.assign(temporary.size(), '\xff');
        }
        session.Flush(); // repeated flush must not enqueue bytes twice
        const auto submittedEnd = NowNs();
        bool beforeDrain = false;
        if (pauseGame) {
            const auto until = std::chrono::steady_clock::now() + 200ms;
            while (!receivedDone && !done && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(1ms);
            beforeDrain = receivedDone.load();
        } else {
            // The benchmark models the production 25 Hz completion cadence.
            const auto deadline = std::chrono::steady_clock::now() + 6s;
            auto tick = std::chrono::steady_clock::now() + 40ms;
            while (!receivedDone && !done && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_until(tick);
                auriga::net::DrainCompletions();
                tick += 40ms;
            }
        }
        PumpUntil([&] { return receivedDone.load() || done.load(); });
        PumpUntil([&] { return done.load() || session.written - writtenBefore == received.size(); });
        allowClose = true;
        client.join();
        PumpUntil([&] { return session.gone && !session.HasPendingIoWork(); });
        if (done.load() && failure) std::rethrow_exception(failure);
        Check(received == payload + suffix, "queued writes lost, duplicated or reordered bytes");
        Check(session.written - writtenBefore == received.size(), "written-byte accounting changed");
        Check(!session.wrongThread, "game callback ran on the I/O thread");
        if (pauseGame) Check(beforeDrain, "second write waited for a game completion drain");
        return {double(receivedAt.load() - submittedAt) / 1e6, double(submittedEnd - submittedAt) / 1e6,
                session.outputs - outputsBefore};
    } catch (...) {
        allowClose = true;
        session.Close();
        if (client.joinable()) client.join();
        PumpUntil([&] { return !session.HasPendingIoWork(); });
        throw;
    }
}

void CancelQueuedWrites(auriga::net::TlsServerContext* tls, const test_tls::Pem& pem, bool peerCloses)
{
    Session session;
    tcp::acceptor acceptor(auriga::net::Io(), tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0));
    const auto port = acceptor.local_endpoint().port();
    std::atomic<bool> ready{false}, finish{false}, done{false};
    std::exception_ptr failure;
    std::thread client([&] {
        try {
            boost::asio::io_context io;
            const auto wait = [&] { ready = true; while (!finish) std::this_thread::sleep_for(1ms); };
            if (tls) {
                ssl::context context(ssl::context::tls_client);
                context.set_verify_mode(ssl::verify_peer);
                context.add_certificate_authority(boost::asio::buffer(pem.cert));
                ssl::stream<tcp::socket> stream(io, context);
                stream.next_layer().connect({boost::asio::ip::make_address("127.0.0.1"), port});
                test_tls::Expect(test_tls::Within(io, [&](test_tls::Done complete) {
                    stream.async_handshake(ssl::stream_base::client, complete);
                }), "cancellation handshake");
                wait();
                boost::system::error_code ignored;
                stream.lowest_layer().close(ignored);
            } else {
                tcp::socket stream(io);
                stream.connect({boost::asio::ip::make_address("127.0.0.1"), port});
                wait();
                boost::system::error_code ignored;
                stream.close(ignored);
            }
        } catch (...) { failure = std::current_exception(); }
        done = true;
    });
    tcp::socket accepted(auriga::net::Io());
    acceptor.accept(accepted);
    session.Accept(std::move(accepted), tls);
    try {
        PumpUntil([&] { return done.load() || (ready.load() && (!tls || session.IsTlsReady())); });
        if (done.load() && failure) std::rethrow_exception(failure);
        const std::string block(32768, 'q');
        for (int i = 0; i < 64; ++i) session.Send(block.data(), static_cast<int>(block.size()));
        if (!peerCloses) session.Close();
        finish = true;
        PumpUntil([&] { return done.load() && session.gone && !session.HasPendingIoWork(); });
        client.join();
        if (failure) std::rethrow_exception(failure);
        Check(!session.wrongThread, "cancellation callback ran on I/O thread");
        // Exercise the same object's new generation after all old work retires.
        session.Reuse();
        Burst(session, tls, pem, 16, 27, true);
    } catch (...) {
        finish = true;
        session.Close();
        if (client.joinable()) client.join();
        PumpUntil([&] { return !session.HasPendingIoWork(); });
        throw;
    }
}

void UnityProbe(auriga::net::TlsServerContext& tls, const test_tls::Pem& pem, const char* readyFile)
{
    BIO* bio = BIO_new_mem_buf(pem.cert.data(), static_cast<int>(pem.cert.size()));
    X509* certificate = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    Check(certificate && X509_digest(certificate, EVP_sha256(), digest, &length), "probe certificate digest");
    X509_free(certificate);
    BIO_free(bio);
    tcp::acceptor acceptor(auriga::net::Io(), tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0));
    acceptor.non_blocking(true);
    {
        std::ofstream ready(readyFile);
        ready << "{\"port\":" << acceptor.local_endpoint().port() << ",\"pin\":\"";
        for (unsigned int i = 0; i < length; ++i) ready << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << unsigned(digest[i]);
        ready << "\"}";
        Check(bool(ready), "probe ready file");
    }
    tcp::socket socket(auriga::net::Io());
    boost::system::error_code ec = boost::asio::error::would_block;
    const auto deadline = std::chrono::steady_clock::now() + 120s;
    while (std::chrono::steady_clock::now() < deadline) {
        acceptor.accept(socket, ec);
        if (!ec) break;
        if (ec != boost::asio::error::would_block) throw std::runtime_error(ec.message());
        std::this_thread::sleep_for(2ms);
    }
    Check(!ec, "Unity client did not connect");
    Session session;
    session.Accept(std::move(socket), &tls);
    try {
        PumpUntil([&] { return (session.IsTlsReady() && session.received > 0) || session.gone; });
        Check(session.IsTlsReady() && session.received == 1, "Unity TLS handshake/read-ready marker");
        std::string payload(512 * 268, '\0');
        for (std::size_t i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 31 + 7) % 251);
        for (std::size_t at = 0; at < payload.size(); at += 268) session.Send(payload.data() + at, 268);
        // The Unity read deadline is shorter than this intentional pause.
        // Receiving the entire burst therefore requires I/O-side progress.
        std::this_thread::sleep_for(500ms);
        PumpUntil([&] { return session.gone && !session.HasPendingIoWork(); });
        Check(!session.wrongThread, "Unity probe callbacks changed threads");
        std::cout << "Unity transport probe: native session retired\n";
    } catch (...) {
        session.Close();
        PumpUntil([&] { return !session.HasPendingIoWork(); });
        throw;
    }
}
}

int main(int argc, char** argv)
{
    auriga::net::Start();
    int result = 0;
    try {
        const bool unityProbe = argc > 2 && std::string(argv[1]) == "--unity-probe";
        const auto pem = test_tls::SelfSigned(unityProbe ? "localhost" : "write-test");
        auto tls = auriga::net::TlsServerContext::FromPem(pem.cert, pem.key);
        Check(tls != nullptr, "test TLS context failed");
        if (unityProbe) {
            UnityProbe(*tls, pem, argv[2]);
        } else if (argc > 1 && (std::string(argv[1]) == "--benchmark" || std::string(argv[1]) == "--benchmark-default-policy")) {
            isolateSmallWritePolicy = std::string(argv[1]) == "--benchmark";
            std::cout << "transport,blocks,block_bytes,trial,receive_ms,submit_ms,writes\n";
            for (bool encrypted : {false, true}) for (const auto [blocks, bytes] :
                 {std::pair{1,27}, std::pair{2,27}, std::pair{128,27}, std::pair{512,268}})
                for (int trial = 0; trial < 20; ++trial) {
                    Session session;
                    const auto r = Burst(session, encrypted ? tls.get() : nullptr, pem, blocks, bytes, false);
                    std::cout << (encrypted ? "TLS" : "TCP") << ',' << blocks << ',' << bytes << ',' << trial
                              << ',' << r.receiveMs << ',' << r.submitMs << ',' << r.writes << '\n';
                }
        } else {
            for (bool encrypted : {false, true}) {
                Session session;
                Burst(session, encrypted ? tls.get() : nullptr, pem, 256, 27, true);
                session.Reuse();
                Burst(session, encrypted ? tls.get() : nullptr, pem, 16, 32768, true);
                session.Reuse();
                Burst(session, encrypted ? tls.get() : nullptr, pem, 2, 27, false, true);
                CancelQueuedWrites(encrypted ? tls.get() : nullptr, pem, false);
                CancelQueuedWrites(encrypted ? tls.get() : nullptr, pem, true);
            }
            std::cout << "peer session writes: " << checks << " checks passed\n";
        }
    } catch (const std::exception& error) {
        std::cerr << "peer session writes failed: " << error.what() << '\n';
        result = 1;
    }
    auriga::net::Stop();
    return result;
}
