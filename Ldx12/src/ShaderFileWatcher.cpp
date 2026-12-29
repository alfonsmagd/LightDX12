#include "Ldx12/ShaderCompiler.hpp"

#include <array>
#include <condition_variable>
#include <map>
#include <mutex>
#include <system_error>

namespace ldx12
{
	using FilePath = std::filesystem::path;
	using Id = ShaderFileWatcher::Id;

	static bool PathLess( const FilePath& left, const FilePath& right )
	{
		return CompareStringOrdinal( left.c_str(), -1, right.c_str(), -1, TRUE ) == CSTR_LESS_THAN;
	}

	using Names = std::set<FilePath, decltype( &PathLess )>;
	using FolderFiles = std::map<FilePath, Names, decltype( &PathLess )>;

	struct Subscription
	{
		std::function<void()> callback;
		FolderFiles folders{ PathLess };
		bool running = false;
		bool pending = false;
		bool stopping = false;
	};

	struct DirectoryWatch
	{
		HANDLE handle = INVALID_HANDLE_VALUE;
		OVERLAPPED request{};
		PTP_WAIT wait = nullptr;
		alignas( DWORD ) std::array<BYTE, 16384> buffer{};
		std::map<Id, Names> subscribers;

		~DirectoryWatch()
		{
			if( wait )
			{
				SetThreadpoolWait( wait, nullptr, nullptr );
				WaitForThreadpoolWaitCallbacks( wait, TRUE );
				CloseThreadpoolWait( wait );
			}

			if( handle != INVALID_HANDLE_VALUE )
			{
				CancelIoEx( handle, &request );
				DWORD bytes = 0;
				GetOverlappedResult( handle, &request, &bytes, TRUE );
				CloseHandle( handle );
			}

			CloseHandle( request.hEvent );
		}

		bool Listen()
		{
			const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
			ResetEvent( request.hEvent );

			if( !ReadDirectoryChangesW( handle, buffer.data(), static_cast<DWORD>( buffer.size() ), FALSE, filter, nullptr, &request, nullptr ) )
			{
				return false;
			}

			SetThreadpoolWait( wait, request.hEvent, nullptr );
			return true;
		}

		void Start( const FilePath& folder )
		{
			handle = CreateFileW( folder.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
				nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr );

			if( handle == INVALID_HANDLE_VALUE )
			{
				throw std::system_error( GetLastError(), std::system_category(), "Cannot watch shader directory" );
			}

			request.hEvent = CreateEventW( nullptr, TRUE, FALSE, nullptr );
			wait = CreateThreadpoolWait( Changed, this, nullptr );

			if( !request.hEvent || !wait || !Listen() )
			{
				throw std::system_error( GetLastError(), std::system_category(), "Cannot register shader notifications" );
			}
		}


		static void CALLBACK Changed( PTP_CALLBACK_INSTANCE instance, void* context, PTP_WAIT, TP_WAIT_RESULT );
	};

	using DirectoryMap = std::map<FilePath, std::unique_ptr<DirectoryWatch>, decltype( &PathLess )>;
	using Subscriptions = std::map<Id, Subscription>;

	static std::mutex watcherMutex;
	static std::condition_variable finished;
	static Id nextId = 1;
	static Subscriptions subscriptions;
	static DirectoryMap directories{ PathLess };

	static void Notify( Id id )
	{
		std::unique_lock<std::mutex> lock( watcherMutex );
		const Subscriptions::iterator found = subscriptions.find( id );
		if( found == subscriptions.end() )
		{
			return;
		}

		Subscription& subscription = found->second;
		if( subscription.stopping )
		{
			return;
		}

		if( subscription.running )
		{
			subscription.pending = true;
			return;
		}

		subscription.running = true;
		do
		{
			subscription.pending = false;
			lock.unlock();
			subscription.callback();
			lock.lock();
		}
		while( subscription.pending && !subscription.stopping );

		subscription.running = false;
		finished.notify_all();
	}

	void CALLBACK DirectoryWatch::Changed( PTP_CALLBACK_INSTANCE instance, void* context, PTP_WAIT, TP_WAIT_RESULT )
	{
		DirectoryWatch& folder = *static_cast<DirectoryWatch*>( context );
		std::set<Id> pending;
		std::unique_lock<std::mutex> lock( watcherMutex );
		DWORD bytes = 0;

		if( folder.subscribers.empty() || !GetOverlappedResult( folder.handle, &folder.request, &bytes, FALSE ) )
		{
			return;
		}

		// On overflow Windows loses the names, so refresh only this folder.
		if( bytes == 0 )
		{
			for( const std::pair<const Id, Names>& subscriber : folder.subscribers )
			{
				pending.insert( subscriber.first );
			}
		}

		DWORD offset = 0;
		while( offset < bytes )
		{
			const FILE_NOTIFY_INFORMATION* change = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>( folder.buffer.data() + offset );
			const FilePath name( std::wstring( change->FileName, change->FileNameLength / sizeof( wchar_t ) ) );

			for( const std::pair<const Id, Names>& subscriber : folder.subscribers )
			{
				if( subscriber.second.contains( name ) )
				{
					pending.insert( subscriber.first );
				}
			}

			if( change->NextEntryOffset == 0 )
			{
				break;
			}

			offset += change->NextEntryOffset;
		}

		folder.Listen();
		// A reload may remove this folder. Only IDs are needed from here on.
		DisassociateCurrentThreadFromCallback( instance );
		lock.unlock();

		for( const Id id : pending )
		{
			Notify( id );
		}
	}

	ShaderFileWatcher::Id ShaderFileWatcher::Subscribe( std::function<void()> callback )
	{
		std::lock_guard<std::mutex> lock( watcherMutex );
		const Id id = nextId++;

		subscriptions[ id ].callback = std::move( callback );
		return id;
	}

	using UnusedFolders = std::list<std::unique_ptr<DirectoryWatch>>;

	static void RemoveFolders( Id id, const FolderFiles& folders, const FolderFiles& keep, UnusedFolders& unused )
	{
		for( const FolderFiles::value_type& folder : folders )
		{
			if( keep.contains( folder.first ) )
			{
				continue;
			}

			const DirectoryMap::iterator watch = directories.find( folder.first );
			watch->second->subscribers.erase( id );
			if( watch->second->subscribers.empty() )
			{
				unused.push_back( std::move( watch->second ) );
				directories.erase( watch );
			}
		}
	}

	void ShaderFileWatcher::UpdateFiles( Id id, const Files& files )
	{
		FolderFiles grouped{ PathLess };
		for( const FilePath& file : files )
		{
			const FilePath path = std::filesystem::weakly_canonical( std::filesystem::absolute( file ) );

			const FilePath directory = path.parent_path();
			FolderFiles::iterator folder = grouped.try_emplace( directory, PathLess ).first;

			folder->second.insert( path.filename() );
		}

		UnusedFolders unused;
		std::lock_guard<std::mutex> lock( watcherMutex );
		const Subscriptions::iterator found = subscriptions.find( id );
		if( found == subscriptions.end() )
		{
			return;
		}

		FolderFiles& previous = found->second.folders;
		for( const FolderFiles::value_type& folder : grouped )
		{
			if( !directories.contains( folder.first ) )
			{
				std::unique_ptr<DirectoryWatch> watch = std::make_unique<DirectoryWatch>();
				watch->Start( folder.first );
				directories.emplace( folder.first, std::move( watch ) );
			}

			directories.at( folder.first )->subscribers.insert_or_assign( id, folder.second );
		}

		RemoveFolders( id, previous, grouped, unused );
		previous = std::move( grouped );
	}

	void ShaderFileWatcher::Unsubscribe( Id id )
	{
		UnusedFolders unused;
		std::unique_lock<std::mutex> lock( watcherMutex );
		const Subscriptions::iterator found = subscriptions.find( id );
		if( found == subscriptions.end() )
		{
			return;
		}

		// Finish any active reload before releasing the pipeline.
		Subscription& subscription = found->second;
		subscription.stopping = true;
		finished.wait( lock, [ &subscription ] { return !subscription.running; } );

		RemoveFolders( id, subscription.folders, FolderFiles{ PathLess }, unused );
		subscriptions.erase( found );
	}
}
