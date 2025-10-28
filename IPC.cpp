template <TriviallyCopyable T>
ExpectedData<IPCSender<T>, int> IPCSender<T>::create(
    const std::filesystem::path& socket_path
)
{
    UNIXDatagramSocket socket = TRY(UNIXDatagramSocket::create());

    return IPCSender<T>(std::move(socket), socket_path);
}

template <TriviallyCopyable T>
IPCSender<T>::IPCSender(UNIXDatagramSocket&& socket, const std::filesystem::path& socket_path)
    : socket_(std::move(socket))
{
    receiver_addr_.sun_family = AF_UNIX;
    std::memset(receiver_addr_.sun_path, 0, sizeof(receiver_addr_.sun_path));
    std::memcpy(receiver_addr_.sun_path, socket_path.string().data(), socket_path.string().size());
}

template <TriviallyCopyable T>
IPCSender<T>::~IPCSender()
{
}

template <TriviallyCopyable T>
Expected<void> IPCSender<T>::send(const T& data)
{
    auto res = socket_.sendTo(receiver_addr_, data);
    if (!res) {
        return Unexpected{IPCError::SendError};
    }
    if (res != sizeof(T)) {
        return Unexpected{IPCError::SendError};
    }
    return {};
}

template <TriviallyCopyable T>
class IPCReceiver
{
public:
    static ExpectedData<IPCReceiver, int> create(
        const std::filesystem::path& socket_path
    );

    ~IPCReceiver();

    IPCReceiver(IPCReceiver const&) = delete;
    IPCReceiver& operator=(IPCReceiver const&) noexcept = delete;

    IPCReceiver(IPCReceiver&& other) noexcept
        : socket_(std::move(other.socket_)),
          pfd_(other.pfd_),
          socket_path_(std::move(other.socket_path_))
    {
        other.pfd_.fd = -1;
        other.pfd_.events = 0;
        other.socket_path_.clear();
    }

    IPCReceiver& operator=(IPCReceiver&& other) noexcept
    {
        if (this != &other) {
            socket_ = std::move(other.socket_);
            pfd_ = other.pfd_;
            socket_path_ = std::move(other.socket_path_);

            other.pfd_.fd = -1;
            other.pfd_.events = 0;
            other.socket_path_.clear();
        }
        return *this;
    }

    /// Blocking receive with timeout (ms). timeout_ms = -1 => wait forever, 0 => non-blocking
    Expected<T> recvBlocking(int timeout_ms);

private:
    UNIXDatagramSocket socket_;
    struct pollfd pfd_{};
    std::filesystem::path socket_path_;

    IPCReceiver(UNIXDatagramSocket&& socket, const std::filesystem::path& socket_path)
        : socket_(std::move(socket)), socket_path_(socket_path)
    {
        pfd_.fd = socket_.fd();
        pfd_.events = POLLIN;
    }
};

template <TriviallyCopyable T>
ExpectedData<IPCReceiver<T>, int> IPCReceiver<T>::create(
    const std::filesystem::path& socket_path
)
{
    UNIXDatagramSocket socket = TRY(UNIXDatagramSocket::create());

    // // Remove old socket file
    if (!socket_path.empty()) {
        unlink(socket_path.c_str());
    }

    auto bind_result = socket.bind(socket_path);
    if (!bind_result) {
        socket.shutdown();
        return UnexpectedData<int>{bind_result.error()};
    }

    return IPCReceiver<T>(std::move(socket), socket_path);
}

template <TriviallyCopyable T>
IPCReceiver<T>::~IPCReceiver()
{
    socket_.shutdown();

    if (!socket_path_.empty()) {
        unlink(socket_path_.c_str());
    }
}

template <TriviallyCopyable T>
Expected<T> IPCReceiver<T>::recvBlocking(int timeout_ms)
/// Blocking receive with timeout (ms). timeout_ms = -1 => wait forever, 0 => non-blocking
{

    while (true) {
        int poll_res = poll(&pfd_, 1, timeout_ms);

        if (poll_res > 0) {
            T msg{};
            socket_.recv(msg);

            return msg;

        } else if (poll_res == 0) {
            return Unexpected{IPCError::Empty};
        } else {
            return Unexpected{IPCError::RecvError};
        }
    }
}

class UNIXDatagramSocket
{
public:
    static ExpectedData<UNIXDatagramSocket, int> create();

    UNIXDatagramSocket(SocketRAII socket)
        : socket_(std::move(socket))
    {
    }

    ExpectedData<void, int> bind(const std::filesystem::path& socket_path);

    SocketT fd() const;

    template <TriviallyCopyable T>
    ExpectedData<size_t, int> sendTo(sockaddr_un addr, const T& data);

    template <TriviallyCopyable T>
    ExpectedData<void, int> recv(T& msg);

    void shutdown();

    ~UNIXDatagramSocket()
    {
    }

    UNIXDatagramSocket(const UNIXDatagramSocket&) = delete;
    UNIXDatagramSocket(UNIXDatagramSocket&& other) noexcept
        : is_shutdown_(static_cast<bool>(other.is_shutdown_)), socket_(std::move(other.socket_))
    {
        other.is_shutdown_ = true;
    }

    UNIXDatagramSocket& operator=(const UNIXDatagramSocket& other) = delete;
    UNIXDatagramSocket& operator=(UNIXDatagramSocket&& other) noexcept
    {
        socket_ = std::move(other.socket_);
        is_shutdown_ = static_cast<bool>(other.is_shutdown_);
        return *this;
    }

private:
    std::atomic_bool is_shutdown_ = false;
    SocketRAII socket_;
};


template <TriviallyCopyable T>
ExpectedData<size_t, int> UNIXDatagramSocket::sendTo(sockaddr_un addr, const T& data)
{
    ssize_t nbytes = ::sendto(
        socket_.fd(),
        &data,
        sizeof(T),
        0,
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        reinterpret_cast<sockaddr*>(&addr),
        sizeof(addr)
    );

    if (nbytes < 0) {
        return UnexpectedData<int>{{NetworkError::Send, errno}};
    } else {
        return static_cast<size_t>(nbytes);
    }
}

template <TriviallyCopyable T>
ExpectedData<void, int> UNIXDatagramSocket::recv(T& msg)
{
    ssize_t n = ::recv(socket_.fd(), &msg, sizeof(msg), 0);
    if (n == -1) {
        int err = get_system_error();
        return UnexpectedData<int>{NetworkError::Receive, err};
    }
    if (n != sizeof(msg)) {
        return UnexpectedData<int>{{NetworkError::Truncated, errno}};
    }
    return {};
}

ExpectedData<UNIXDatagramSocket, int> UNIXDatagramSocket::create()
{
    SocketRAII sock = socket(AF_UNIX, SOCK_DGRAM, 0);

    if (sock == INVALID_SOCK) {
        int err = get_system_error();
        return UnexpectedData<int>{{NetworkError::InvalidSocket, err}};
    }
    return UNIXDatagramSocket{std::move(sock)};
}

ExpectedData<void, int> UNIXDatagramSocket::bind(const std::filesystem::path& socket_path)
{
    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    std::memset(addr.sun_path, 0, sizeof(addr.sun_path));

    std::string path_str = socket_path.string();
    if (path_str.size() >= sizeof(addr.sun_path)) {
        return UnexpectedData<int>{{NetworkError::Bind, ENAMETOOLONG}};
    }
    std::size_t copy_len = std::min(path_str.size(), sizeof(addr.sun_path) - 1);
    std::memcpy(addr.sun_path, path_str.data(), copy_len);

    int res_bind = ::bind(
        socket_.fd(),
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-reinterpret-cast)
        reinterpret_cast<sockaddr*>(&addr),
        sizeof(addr)
    );
    if (res_bind != 0) {
        int err = get_system_error();
        syslog(LOG_USER, "Cannot bind %s %d", socket_path.c_str(), errno);
        return UnexpectedData<int>{{NetworkError::Bind, err}};
    }
    return {};
}

SocketT UNIXDatagramSocket::fd() const
{
    return socket_.fd();
}

void UNIXDatagramSocket::shutdown()
{
    is_shutdown_ = true;
    ::shutdown(socket_.fd(), SHUT_RDWR);
}