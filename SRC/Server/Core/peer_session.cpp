#include "stdafx.h"
#include "peer_session.h"
#include "tls.h"

#include <boost/asio/ssl.hpp>

struct PeerSession::TlsStream
{
	TlsStream(auriga::net::tcp::socket&& sock, boost::asio::ssl::context& context)
		: stream(std::move(sock), context)
	{
	}

	boost::asio::ssl::stream<auriga::net::tcp::socket> stream;
};

PeerSession::PeerSession() : m_socket(auriga::net::Io()),
                             m_lastReceive(std::chrono::steady_clock::now()),
                             m_lastHeartbeat(std::chrono::steady_clock::now())
{
}

PeerSession::~PeerSession() = default;

socket_t PeerSession::GetSocketId() const
{
	return m_socketHandle;
}

bool PeerSession::HasPendingIoWork() const
{
	return m_pendingAsyncOps.load(std::memory_order_acquire) > 0 ||
		m_queuedCompletions.load(std::memory_order_acquire) > 0;
}

int64_t PeerSession::IdleSeconds() const
{
	return std::chrono::duration_cast<std::chrono::seconds>(
		std::chrono::steady_clock::now() - m_lastReceive).count();
}

void PeerSession::SetHeartbeat(int intervalSeconds, int timeoutSeconds)
{
	m_heartbeatInterval = intervalSeconds;
	m_heartbeatTimeout = timeoutSeconds;
	m_lastHeartbeat = std::chrono::steady_clock::now();
}

void PeerSession::CheckHeartbeat()
{
	if (m_bSessionDestroyed || !m_ioConnected)
		return;

	const auto now = std::chrono::steady_clock::now();

	// A peer that opens a TLS connection and never completes the handshake
	// would otherwise hold the session.
	if (m_tls && !m_tlsReady && now - m_tlsStarted >= m_tlsHandshakeTimeout)
	{
		OnPeerGone();
		return;
	}

	if (m_heartbeatInterval <= 0)
		return;

	if (m_heartbeatTimeout > 0 &&
		now - m_lastReceive >= std::chrono::seconds(m_heartbeatTimeout))
	{
		OnPeerGone();
		return;
	}

	if (now - m_lastHeartbeat >= std::chrono::seconds(m_heartbeatInterval))
	{
		m_lastHeartbeat = now;
		OnHeartbeatSend();
	}
}

void PeerSession::CreateBuffers(int input_size, int output_size)
{
	m_lpInputBuffer = buffer_new(input_size);
	m_lpOutputBuffer = buffer_new(output_size);
}

void PeerSession::AttachSocket(auriga::net::tcp::socket&& sock)
{
	m_socket = std::move(sock);
	m_socketHandle = static_cast<socket_t>(m_socket.native_handle());
	m_ioConnected = true;
	m_lastReceive = std::chrono::steady_clock::now();
	m_lastHeartbeat = m_lastReceive;
}

void PeerSession::AttachTlsSocket(auriga::net::tcp::socket&& sock, auriga::net::TlsServerContext& context)
{
	m_tls = std::make_unique<TlsStream>(std::move(sock), context.Native());
	m_socketHandle = static_cast<socket_t>(m_tls->stream.lowest_layer().native_handle());
	m_ioConnected = true;
	m_tlsReady = false;
	m_readAfterTls = false;
	m_lastReceive = std::chrono::steady_clock::now();
	m_lastHeartbeat = m_lastReceive;
	m_tlsStarted = m_lastReceive;

	const uint64_t generation = m_generation;
	m_pendingAsyncOps.fetch_add(1, std::memory_order_acq_rel);

	auriga::net::PostIo([this, generation]() { ArmTlsHandshake(generation); });
}

void PeerSession::ArmTlsHandshake(uint64_t generation)
{
	m_tls->stream.async_handshake(boost::asio::ssl::stream_base::server,
		[this, generation](const boost::system::error_code & ec)
		{
			QueueGameCompletion(generation, [this, ec]() { OnTlsHandshake(ec); });
		});
}

void PeerSession::OnTlsHandshake(const boost::system::error_code & ec)
{
	if (ec)
	{
		if (ec != boost::asio::error::operation_aborted)
			OnPeerGone();
		return;
	}

	m_tlsReady = true;
	m_lastReceive = std::chrono::steady_clock::now();

	if (m_readAfterTls)
		StartRead();

	StartWrite();
}

void PeerSession::ResetSession()
{
	assert(!HasPendingIoWork() && "retire old I/O before reusing a session");
	++m_generation;
	m_bSessionDestroyed = false;
	m_stagedOutputBytes = 0;
	m_writeQueue.clear();
	m_ioWritePending = false;
	m_ioWriteStopped = false;
	m_ioConnected = false;
	m_socketHandle = static_cast<socket_t>(INVALID_SOCKET);
	m_tlsReady = false;
	m_readAfterTls = false;
	m_lastReceive = std::chrono::steady_clock::now();
	m_lastHeartbeat = m_lastReceive;
}

void PeerSession::CloseSocket()
{
	m_ioConnected = false;
	m_socketHandle = static_cast<socket_t>(INVALID_SOCKET);

	// The socket may only be touched on the io thread. When io work is
	// still outstanding (or a completion is queued for this session) the
	// close has to go through the io thread as well; the object is kept
	// alive by the extra pending token until that close ran.
	if (m_pendingAsyncOps.load(std::memory_order_acquire) > 0 ||
		m_queuedCompletions.load(std::memory_order_acquire) > 0)
	{
		const uint64_t generation = m_generation;
		m_pendingAsyncOps.fetch_add(1, std::memory_order_acq_rel);

		auriga::net::PostIo([this, generation]() { IoClose(generation); });
		return;
	}

	CloseTransport();
}

void PeerSession::CloseTransport()
{
	// The caller either owns a close-operation token on the I/O thread,
	// or there is no pending I/O at all. The active write owns its buffer
	// through its handler; only writes which have not started are dropped.
	m_ioWriteStopped = true;
	DiscardQueuedWrites();
	boost::system::error_code ec;

	if (m_tls)
		m_tls->stream.lowest_layer().close(ec);
	else
		m_socket.close(ec);
}

void PeerSession::DestroySession()
{
	if (m_bSessionDestroyed)
		return;

	m_bSessionDestroyed = true;

	CloseSocket();

	if (m_lpInputBuffer)
	{
		buffer_delete(m_lpInputBuffer);
		m_lpInputBuffer = nullptr;
	}

	if (m_lpOutputBuffer)
	{
		buffer_delete(m_lpOutputBuffer);
		m_lpOutputBuffer = nullptr;
	}
}

void PeerSession::IoClose(uint64_t generation)
{
	CloseTransport();

	// Consume the token that CloseSocket() acquired for this post.
	QueueGameCompletion(generation, []() {});
}

void PeerSession::StartRead()
{
	if (m_bSessionDestroyed || m_deletePending || !m_ioConnected)
		return;

	// The read loop starts once the TLS stream is up (OnTlsHandshake).
	if (m_tls && !m_tlsReady)
	{
		m_readAfterTls = true;
		return;
	}

	const uint64_t generation = m_generation;
	m_pendingAsyncOps.fetch_add(1, std::memory_order_acq_rel);

	auriga::net::PostIo([this, generation]() { ArmRead(generation); });
}

void PeerSession::ArmRead(uint64_t generation)
{
	auto handler = [this, generation](const boost::system::error_code & ec, std::size_t bytes)
		{
			const bool rearm = (!ec && bytes > 0);

			// Acquire the token for the follow-up read before the handoff,
			// so the deferred-delete check can never observe a zero count
			// while the next read is already in flight.
			if (rearm)
				m_pendingAsyncOps.fetch_add(1, std::memory_order_acq_rel);

			std::vector<char> data;

			if (rearm)
				data.assign(m_readChunk.data(), m_readChunk.data() + bytes);

			QueueGameCompletion(generation,
				[this, ec, data = std::move(data)]() mutable
				{
					OnRead(ec, std::move(data));
				});

			// The re-arm stays on the io thread: the live stream does not
			// wait for the next game tick.
			if (rearm)
				ArmRead(generation);
		};

	if (m_tls)
		m_tls->stream.async_read_some(boost::asio::buffer(m_readChunk), std::move(handler));
	else
		m_socket.async_read_some(boost::asio::buffer(m_readChunk), std::move(handler));
}

void PeerSession::OnRead(const boost::system::error_code & ec, std::vector<char> data)
{
	if (ec)
	{
		if (ec != boost::asio::error::operation_aborted)
			OnPeerGone();
		return;
	}

	if (data.empty())
	{
		OnPeerGone();
		return;
	}

	m_lastReceive = std::chrono::steady_clock::now();

	if (m_lpInputBuffer)
	{
		buffer_write(m_lpInputBuffer, data.data(), static_cast<int>(data.size()));
		OnInput();
	}
}

void PeerSession::QueueOutput(const void * data, int size)
{
	if (!m_lpOutputBuffer || size <= 0)
		return;

	buffer_write(m_lpOutputBuffer, data, size);
	StartWrite();
}

void PeerSession::StartWrite()
{
	if (m_bSessionDestroyed || m_deletePending || !m_ioConnected)
		return;

	// Output queued before the TLS stream is up waits in the buffer; the
	// handshake completion flushes it.
	if (m_tls && !m_tlsReady)
		return;

	const int bytes = m_lpOutputBuffer ? static_cast<int>(buffer_size(m_lpOutputBuffer)) : 0;

	if (bytes <= 0 || static_cast<std::size_t>(bytes) <= m_stagedOutputBytes)
		return;

	// Submit only the new suffix, even if earlier writes are still awaiting
	// their game-thread completion. No I/O handler touches the game buffer.
	const char * readPoint = static_cast<const char *>(buffer_read_peek(m_lpOutputBuffer));
	std::vector<char> chunk(readPoint + m_stagedOutputBytes, readPoint + bytes);
	m_stagedOutputBytes = static_cast<std::size_t>(bytes);

	const uint64_t generation = m_generation;
	m_pendingAsyncOps.fetch_add(1, std::memory_order_acq_rel);

	auriga::net::PostIo([this, generation, chunk = std::move(chunk)]() mutable {
		EnqueueWrite(generation, std::move(chunk));
	});
}

void PeerSession::EnqueueWrite(uint64_t generation, std::vector<char> bytes)
{
	if (m_ioWriteStopped)
	{
		// This post still owns a token, even if close/write failure won the
		// race. Retire it without touching a closed stream or game buffers.
		QueueGameCompletion(generation, []() {});
		return;
	}
	m_writeQueue.push_back({generation, std::move(bytes)});
	ArmWrite();
}

void PeerSession::DiscardQueuedWrites()
{
	while (!m_writeQueue.empty())
	{
		const auto generation = m_writeQueue.front().generation;
		m_writeQueue.pop_front();
		QueueGameCompletion(generation, []() {});
	}
}

void PeerSession::ArmWrite()
{
	if (m_ioWriteStopped || m_ioWritePending || m_writeQueue.empty())
		return;

	auto batch = std::move(m_writeQueue.front());
	m_writeQueue.pop_front();
	// Coalesce the burst which accumulated behind the active write. This
	// retains batching without waiting for another simulation tick or
	// issuing a TLS write for each small application packet.
	std::size_t total = batch.bytes.size();
	std::size_t merged = 0;
	for (const auto& next : m_writeQueue)
	{
		if (next.generation != batch.generation)
			break;
		total += next.bytes.size();
		++merged;
	}
	if (merged)
	{
		batch.bytes.reserve(total);
		for (std::size_t i = 0; i < merged; ++i)
		{
			const auto& bytes = m_writeQueue.front().bytes;
			batch.bytes.insert(batch.bytes.end(), bytes.begin(), bytes.end());
			m_writeQueue.pop_front();
		}
		// One token now covers this aggregate operation; it still keeps the
		// session alive until its game completion has been queued.
		m_pendingAsyncOps.fetch_sub(static_cast<int>(merged), std::memory_order_acq_rel);
	}
	auto bytes = std::make_shared<std::vector<char>>(std::move(batch.bytes));
	m_ioWritePending = true;
	auto handler = [this, generation = batch.generation, bytes](const boost::system::error_code & ec, std::size_t bytes_transferred)
		{
			m_ioWritePending = false;
			if (ec)
			{
				m_ioWriteStopped = true;
				DiscardQueuedWrites();
			}
			else
				ArmWrite();

			// All I/O-side work precedes this handoff: once the game thread
			// consumes the final token, it may delete the session immediately.
			QueueGameCompletion(generation,
				[this, ec, bytes_transferred]()
				{
					OnWrite(ec, bytes_transferred);
				});
		};

	if (m_tls)
		boost::asio::async_write(m_tls->stream, boost::asio::buffer(*bytes), std::move(handler));
	else
		boost::asio::async_write(m_socket, boost::asio::buffer(*bytes), std::move(handler));
}

void PeerSession::OnWrite(const boost::system::error_code & ec, std::size_t bytes)
{
	if (ec)
	{
		if (ec != boost::asio::error::operation_aborted)
			OnPeerGone();
		return;
	}

	assert(bytes <= m_stagedOutputBytes);
	m_stagedOutputBytes -= bytes;
	buffer_read_proceed(m_lpOutputBuffer, static_cast<int>(bytes));
	OnBytesWritten(bytes);

	if (buffer_size(m_lpOutputBuffer) > 0)
		StartWrite();

	OnOutput();
}

void PeerSession::QueueGameCompletion(uint64_t generation, std::function<void()> fn)
{
	// The queued counter is bumped before the completion becomes visible to
	// the game thread and released when the game loop ran it, so the
	// deferred-delete check can never free the session while a completion
	// still references it.
	m_queuedCompletions.fetch_add(1, std::memory_order_acq_rel);

	auriga::net::PostCompletion(
		[this, generation, fn = std::move(fn)]() mutable
		{
			m_queuedCompletions.fetch_sub(1, std::memory_order_acq_rel);

			if (generation != m_generation || m_bSessionDestroyed || m_deletePending)
				return;

			fn();
		});

	m_pendingAsyncOps.fetch_sub(1, std::memory_order_acq_rel);
}
