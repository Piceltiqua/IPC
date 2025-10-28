template <TriviallyCopyable T>
class IPCSender
{
public:
    static ExpectedData<IPCSender<T>, int> create(
        const std::filesystem::path& socket_path
    );

    ~IPCSender();

    IPCSender(IPCSender const&) = delete;
    IPCSender& operator=(IPCSender const&) noexcept = delete;

    IPCSender(IPCSender&& other) noexcept
        : socket_(std::move(other.socket_)),
          receiver_addr_(other.receiver_addr_)
    {
        std::memset(&other.receiver_addr_, 0, sizeof(other.receiver_addr_));
    }

    IPCSender& operator=(IPCSender&& other) noexcept
    {
        if (this != &other)
        {
            socket_ = std::move(other.socket_);
            receiver_addr_ = other.receiver_addr_;

            std::memset(&other.receiver_addr_, 0, sizeof(other.receiver_addr_));
        }
        return *this;
    }

    Expected<void> send(const T& data);

private:
    UNIXDatagramSocket socket_;
    sockaddr_un receiver_addr_{};

    IPCSender(UNIXDatagramSocket&& socket, const std::filesystem::path& socket_path);
};
