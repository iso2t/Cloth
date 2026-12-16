// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <semantic/checked_program.hpp>
#include <semantic/storage_path.hpp>

namespace cloth::semantic {

	struct FlowFact {
		ResolvedType    type;
		ResultTypes     nominalTests  = {};
		NumericConstant number        = {};
		BorrowTarget    pointerTarget = {};
		StorageRegion   pointerRegion = {};
		bool            operator==(const FlowFact &other) const;
	};

	using Narrowing = std::map<StoragePlace, FlowFact>;
	using JumpPaths = std::map<const LoopTarget *, Narrowing>;

	struct Exits {
		bool      returned = false;
		JumpPaths breaks, continues;
		bool      operator==(const Exits &) const = default;
	};

	struct FlowState {
		Narrowing narrowed;
		Exits     exits;
		bool      operator==(const FlowState &) const = default;
	};

	struct BorrowWrite {
		ResolvedType type;
		BorrowTarget target;
		auto         operator<=>(const BorrowWrite &) const = default;
	};

	struct ReceiverWrite {
		StoragePlace place;
		// A known insert/remove position limits the change to the suffix starting there.
		std::optional<IntegerValue> firstIndex                               = {};
		auto                        operator<=>(const ReceiverWrite &) const = default;
	};

	struct WriteEffects {
		std::set<StoragePlace>  places;
		std::set<ReceiverWrite> receivers;
		bool                   sharedFields         = false;
		bool                   writesBorrowedFields = false;
		std::set<BorrowWrite>  borrows              = {};

		void include (const WriteEffects &other);
	};

	struct Binding {
		// An unannotated binding after a noncontinuing initializer has no stored value.
		std::optional<ResolvedType>         type;
		const Token                        *name;
		bool                                mutableBinding;
		std::shared_ptr<const std::string>  constantText      = {};
		std::optional<bool>                 constantTruth     = {};
		bool                                deferred          = false;
		bool                                constrained       = false;
		const Token                        *heapAllocation    = nullptr;
		bool                                pendingHeapResult = false;
		std::set<const Token *>             heapSources       = {};
		StorageRegion                       storageRegion     = {};
		std::vector<StorageRegion>          pointerRegions    = {};
		BorrowTarget                        alias             = {};
		bool                                unknownStorage    = false;
		std::shared_ptr<const WriteEffects> effects           = {};
		// A deferred read inside a loop also accounts for writes in unreachable source in the deferred body.
		std::shared_ptr<const WriteEffects> presenceWrites = {};

		// Moves preserve the storage and its flow facts through all owning names.
		[[nodiscard]] const Token *valueRoot () const {
			return heapAllocation ? heapAllocation : name;
		}

		[[nodiscard]] const Token *storageRoot () const {
			return alias.slot ? alias.slot : valueRoot();
		}
	};

}
